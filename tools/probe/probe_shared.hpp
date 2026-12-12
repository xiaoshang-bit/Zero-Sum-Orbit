#pragma once
#include <cstdint>

namespace moonflight::diagnostics {
// Windows x64 local shared memory, version 1. phase_uptime_ms is the absolute
// GetTickCount64 value. Writer increments sequence before and after each update;
// a reader accepts matching even sequence values only. No pointers cross it.
struct ProbeSharedState {
    std::uint32_t version;
    std::uint32_t process_id;
    volatile long sequence;
    std::uint32_t reserved;
    std::uint64_t phase_uptime_ms;
    std::uint64_t process_frames;
    char phase[96];
};
#ifdef _WIN32
static_assert(sizeof(long) == 4, "Probe sequence requires the Windows LONG ABI");
static_assert(sizeof(ProbeSharedState) == 128, "Probe shared ABI must remain fixed");
#endif
} // namespace moonflight::diagnostics
