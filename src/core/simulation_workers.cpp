#include "simulation_workers.hpp"
#include "orbit.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <system_error>

namespace moonflight {
namespace {
constexpr size_t limit = 8;
std::atomic<size_t> configured{0};
thread_local bool in_batch = false;
using Batch = std::function<void(size_t,size_t)>;

struct Lane {
    std::condition_variable wake;
    std::thread thread;
    bool ready = false;
    std::exception_ptr error;
};
class SimulationPool {
    std::array<Lane,limit> lanes;
    std::mutex dispatch, state;
    std::condition_variable completed;
    bool stop = false;
    size_t total = 0, active = 0, pending = 0;
    const Batch* task = nullptr;
    std::string frame;

    void run(size_t id) noexcept {
        const size_t base = total / active, extra = total % active;
        const size_t begin = base * id + std::min(extra,id);
        auto& lane = lanes[id];
        lane.error = nullptr;
        in_batch = true;
        try {
            // Each background thread has its own ephemeris cache and gravity frame.
            struct FrameScope {
                std::string prior;
                explicit FrameScope(const std::string& next) : prior(gravity_frame()) {
                    if (prior != next) set_gravity_frame(next);
                }
                ~FrameScope() { if (gravity_frame() != prior) set_gravity_frame(prior); }
            } scope(frame);
            (*task)(begin, begin + base + (id < extra));
        } catch (...) {
            lane.error = std::current_exception();
        }
        in_batch = false;
    }
    void worker(size_t id) {
        auto& lane = lanes[id];
        std::unique_lock<std::mutex> lock(state);
        for (;;) {
            lane.wake.wait(lock, [&]{ return lane.ready || stop; });
            if (stop) return;
            lane.ready = false;
            lock.unlock();
            run(id);
            lock.lock();
            if (--pending == 0) completed.notify_one();
        }
    }
public:
    ~SimulationPool() { shutdown(); }
    void shutdown() {
        std::lock_guard<std::mutex> owner(dispatch);
        {
            std::lock_guard<std::mutex> lock(state);
            stop = true;
            for (auto& lane : lanes) if (lane.thread.joinable()) lane.wake.notify_one();
        }
        for (auto& lane : lanes) if (lane.thread.joinable()) lane.thread.join();
        stop = false;
    }
    size_t submit(size_t count, size_t participants, const Batch& fn) {
        std::unique_lock<std::mutex> owner(dispatch, std::try_to_lock);
        if (!owner) { fn(0,count); return 1; }
        {
            std::lock_guard<std::mutex> lock(state);
            frame = gravity_frame();
            total = count;
            task = &fn;
            active = participants;
            for (size_t i = 1; i < active; ++i) {
                auto& lane = lanes[i];
                if (!lane.thread.joinable()) {
                    try { lane.thread = std::thread(&SimulationPool::worker,this,i); }
                    catch (const std::system_error&) { active = i; break; }
                }
                lane.ready = true;
                lane.wake.notify_one();
            }
            pending = active - 1;
        }
        run(0);
        std::unique_lock<std::mutex> lock(state);
        completed.wait(lock,[&]{return pending == 0;});
        task = nullptr;
        // Always join the batch before propagating errors or releasing captures.
        for (size_t i = 0; i < active; ++i)
            if (lanes[i].error) std::rethrow_exception(lanes[i].error);
        return active;
    }
};
SimulationPool& pool() { static SimulationPool instance; return instance; }
}
size_t simulation_workers() {
    static const size_t automatic = std::clamp<size_t>(std::thread::hardware_concurrency()/2,1,limit);
    const size_t requested = configured.load(std::memory_order_relaxed);
    return requested ? requested : automatic;
}
void set_simulation_workers(size_t participants) {
    configured.store(std::min(limit,participants),std::memory_order_relaxed);
}
size_t parallel_batches(size_t count, size_t min_batch, const Batch& fn) {
    if (!count) return 0;
    const size_t participants = std::min(simulation_workers(),count/std::max<size_t>(1,min_batch));
    if (participants < 2 || in_batch) { fn(0,count); return 1; }
    return pool().submit(count,participants,fn);
}
void shutdown_simulation_workers() { pool().shutdown(); }
}
