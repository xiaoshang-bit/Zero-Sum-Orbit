#pragma once
#include "core/common.hpp"
#include <atomic>
#include <mutex>
#include <string>

namespace moonflight::diagnostics {

struct ProbeStartError {
    const char* stage="";
    uint32_t win32_error=0;
};

// Owns only files in one uniquely created diagnostics session directory. It
// does not call Godot singletons and remains safe during engine shutdown.
class RuntimeProbe final {
public:
    RuntimeProbe()=default;
    ~RuntimeProbe() noexcept;
    RuntimeProbe(const RuntimeProbe&)=delete;
    RuntimeProbe& operator=(const RuntimeProbe&)=delete;

    bool start(const std::wstring& user_dir,ProbeStartError* error=nullptr) noexcept;
    void event(const std::string& name,const Json& fields=Json::object()) noexcept;
    void heartbeat(const Json& fields) noexcept;
    void phase(const std::string& name,uint64_t process_frames=0) noexcept;
    void stop() noexcept;
    bool enabled() const noexcept {return enabled_.load(std::memory_order_relaxed);}
    std::wstring session_directory() const;
    std::wstring heartbeat_path() const;

private:
    mutable std::mutex mutex_;
    std::atomic<bool> enabled_{false};
    std::atomic<bool> phase_enabled_{false};
    std::atomic_flag phase_busy_=ATOMIC_FLAG_INIT;
    void* log_handle_=nullptr;
    void* mapping_handle_=nullptr;
    void* shared_state_=nullptr;
    std::wstring directory_,log_path_,health_path_;
    uint64_t start_tick_=0,last_health_tick_=0,log_bytes_=0;
    Json last_health_;
    bool stopped_=true;

    Json record_locked(const std::string& name,const Json& fields) const;
    bool append_locked(const std::string& name,const Json& fields);
    bool rotate_locked();
    bool health_locked(const Json& fields,bool clean_shutdown);
    void close_locked() noexcept;
    void close_shared_locked() noexcept;
    void stop_locked();
};

} // namespace moonflight::diagnostics
