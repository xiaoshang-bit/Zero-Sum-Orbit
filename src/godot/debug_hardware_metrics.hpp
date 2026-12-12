#pragma once

#include "core/common.hpp"
#include <memory>
#include <string>

namespace moonflight::diagnostics {

// Main-thread, read-only counters for the developer overlay. Call only while the
// overlay is visible. Expensive OS counters are cached for at least one second.
// A null value means unavailable or waiting for a second CPU/PDH sample.
class HardwareMetricsSampler {
public:
    HardwareMetricsSampler();
    ~HardwareMetricsSampler();
    HardwareMetricsSampler(const HardwareMetricsSampler&) = delete;
    HardwareMetricsSampler& operator=(const HardwareMetricsSampler&) = delete;

    Json sample(double monotonic_seconds, const std::string& renderer_gpu_name = {});

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace moonflight::diagnostics
