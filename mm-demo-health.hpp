#pragma once

#include "demo-health.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>

// Demo-only radio RAM health measurements (CPU windows use demo-cpu.hpp). The class is independent of vsomeip
// so that threshold handling and the wire values can be tested in isolation.
namespace mm_demo {

class HealthTracker {
public:
    using clock = std::chrono::steady_clock;

    explicit HealthTracker(std::uint64_t requested_ram_bytes) {
        health_.ram_requested_bytes = requested_ram_bytes;
    }

    void set_ram_requested(std::uint64_t bytes) {
        health_.ram_requested_bytes = bytes;
    }

    // Update RAM accounting after a new song's allocation attempt. A failure
    // increments the cumulative counter; the caller owns the 15-second hold.
    void record_ram_allocation(bool acquired, std::uint64_t allocated_bytes,
                               bool warning_active) {
        health_.ram_metrics_valid = true;
        health_.ram_allocated_bytes = allocated_bytes;
        if (!acquired && health_.ram_allocation_failures !=
                         std::numeric_limits<std::uint32_t>::max())
            ++health_.ram_allocation_failures;
        health_.ram = warning_active ? demo_health::Level::Failed
                                     : demo_health::Level::Normal;
    }

    // Reflect pause, obsolete-song cancellation and warning recovery without
    // marking a disabled or not-yet-exercised RAM demo as healthy.
    void refresh_ram(std::uint64_t allocated_bytes, bool warning_active) {
        if (!health_.ram_metrics_valid)
            return;
        health_.ram_allocated_bytes = allocated_bytes;
        health_.ram = warning_active ? demo_health::Level::Failed
                                     : demo_health::Level::Normal;
    }

    demo_health::Message snapshot(clock::time_point) const { return health_; }

private:
    demo_health::Message health_;
};

} // namespace mm_demo
