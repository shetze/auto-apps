#pragma once
#include <cstdint>

namespace demo_mutex {
// Source-lifetime counters; durations are monotonic wall-clock milliseconds.
// valid=0 denotes legacy/unmeasured telemetry, not a measured zero.
struct Metrics {
    std::uint32_t valid=0, available=0, activity=0; // 0 idle, 1 waiting, 2 held
    std::uint32_t wait_ms=0, max_wait_ms=0, hold_ms=0, max_hold_ms=0;
    std::uint32_t contentions=0, timeouts=0, recoveries=0, errors=0;
};
constexpr unsigned kWords=11;
} // namespace demo_mutex
