#pragma once
#include <cstddef>
#include <functional>

namespace moonflight {
// Blocking, disjoint [begin,end) ranges. Callers own all data until return.
// Small, nested, or concurrent calls run inline. Includes the calling thread.
size_t parallel_batches(size_t count, size_t min_batch,
                        const std::function<void(size_t,size_t)>& work);
size_t simulation_workers();
void set_simulation_workers(size_t participants); // 0 auto, 1 serial reference
void shutdown_simulation_workers();
}
