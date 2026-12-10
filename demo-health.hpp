#pragma once

#include "demo-mutex-metrics.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

// Demo-only SOME/IP health field shared by all three workload services.
// A single fixed layout; validity flags distinguish unavailable measurements
// from measured zero. The type identifier is not a layout version.
namespace demo_health {

enum class Level : std::uint8_t {
    Unknown = 0,
    Normal = 1,
    Degraded = 2,
    Failed = 3
};

constexpr std::uint32_t kMagic = 0x41544831u; // ATH1
constexpr std::size_t kWindowOffset = 52;
constexpr std::size_t kMutexOffset = kWindowOffset + 17 * 4;
constexpr std::size_t kPayloadSize = kMutexOffset + demo_mutex::kWords * 4;
constexpr std::uint32_t kUnknown = 0xffffffffu;
constexpr std::uint8_t kCpuMetricsValid = 0x01;
constexpr std::uint8_t kRamMetricsValid = 0x02;
constexpr std::uint8_t kCpuActive = 0x04;
constexpr std::uint8_t kWindowValid = 0x08;

struct Message {
    Level cpu = Level::Unknown;
    Level ram = Level::Unknown;
    bool cpu_metrics_valid = false;
    bool ram_metrics_valid = false;
    std::uint32_t sequence = 0;
    std::uint32_t cpu_share_centi_percent = 0;  // Percent * 100, e.g. 32.50% -> 3250.
    std::uint32_t cpu_wall_ms = 0;
    std::uint32_t cpu_off_ms = 0;
    std::uint32_t cpu_overrun_ms = 0;
    std::uint32_t cpu_deadline_misses = 0;       // Cumulative since service start.
    std::uint64_t ram_requested_bytes = 0;
    std::uint64_t ram_allocated_bytes = 0;
    std::uint32_t ram_allocation_failures = 0;   // Cumulative since service start.
    bool window_valid = false;
    bool cpu_active = false;
    std::uint32_t window_sequence = 0, window_ms = 0, cpu_samples = 0;
    std::uint32_t cpu_period_ms = 0, cycle_deadline_ms = 0;
    std::uint32_t work_misses = 0, cycle_misses = 0, skipped_releases = 0; // window counts
    std::uint32_t cycle_misses_total = 0, skipped_total = 0;
    std::uint32_t max_work_off_ms = 0, max_cycle_overrun_ms = 0;
    std::uint32_t runqueue_ms = kUnknown, max_runqueue_ms = kUnknown;
    std::uint32_t phase_late_ms = kUnknown, guest_steal_centi_percent = kUnknown;
    std::uint32_t max_release_late_ms = kUnknown;
    demo_mutex::Metrics shared_mutex;
};

inline void write_u32(std::vector<std::uint8_t> &bytes, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8)
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

inline void write_u64(std::vector<std::uint8_t> &bytes, std::uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8)
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

inline std::uint32_t read_u32(const std::uint8_t *bytes) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value = (value << 8) | bytes[i];
    return value;
}

inline std::uint64_t read_u64(const std::uint8_t *bytes) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value = (value << 8) | bytes[i];
    return value;
}

inline std::vector<std::uint8_t> encode(const Message &message) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(kPayloadSize);
    write_u32(bytes, kMagic);
    bytes.push_back(static_cast<std::uint8_t>(message.cpu));
    bytes.push_back(static_cast<std::uint8_t>(message.ram));
    bytes.push_back(static_cast<std::uint8_t>(
            (message.cpu_metrics_valid ? kCpuMetricsValid : 0) |
            (message.ram_metrics_valid ? kRamMetricsValid : 0) |
            (message.window_valid && message.cpu_active ? kCpuActive : 0) |
            (message.window_valid ? kWindowValid : 0)));
    bytes.push_back(0); // reserved
    write_u32(bytes, message.sequence);
    write_u32(bytes, message.cpu_share_centi_percent);
    write_u32(bytes, message.cpu_wall_ms);
    write_u32(bytes, message.cpu_off_ms);
    write_u32(bytes, message.cpu_overrun_ms);
    write_u32(bytes, message.cpu_deadline_misses);
    write_u64(bytes, message.ram_requested_bytes);
    write_u64(bytes, message.ram_allocated_bytes);
    write_u32(bytes, message.ram_allocation_failures);
    {
        for (auto v : {message.window_sequence,message.window_ms,message.cpu_samples,
            message.cpu_period_ms,message.cycle_deadline_ms,message.work_misses,
            message.cycle_misses,message.skipped_releases,message.cycle_misses_total,
            message.skipped_total,message.max_work_off_ms,message.max_cycle_overrun_ms,
            message.runqueue_ms,message.max_runqueue_ms,message.phase_late_ms,
            message.guest_steal_centi_percent,message.max_release_late_ms}) write_u32(bytes,v);
    }
    {const auto &m=message.shared_mutex;
        for(auto v:{m.valid,m.available,m.activity,m.wait_ms,m.max_wait_ms,m.hold_ms,m.max_hold_ms,
                    m.contentions,m.timeouts,m.recoveries,m.errors}) write_u32(bytes,v);
    }
    return bytes;
}

inline bool decode(const std::uint8_t *bytes, std::size_t length, Message &message) {
    if (!bytes || length != kPayloadSize || read_u32(bytes) != kMagic ||
        bytes[4] > static_cast<std::uint8_t>(Level::Failed) ||
        bytes[5] > static_cast<std::uint8_t>(Level::Failed) || bytes[7] != 0 ||
        (bytes[6] & ~(kCpuMetricsValid | kRamMetricsValid | kCpuActive | kWindowValid)) != 0 ||
        ((bytes[6] & kCpuActive) && !(bytes[6] & kWindowValid))) return false;

    Message decoded;
    decoded.cpu = static_cast<Level>(bytes[4]);
    decoded.ram = static_cast<Level>(bytes[5]);
    decoded.cpu_metrics_valid = (bytes[6] & kCpuMetricsValid) != 0;
    decoded.ram_metrics_valid = (bytes[6] & kRamMetricsValid) != 0;
    decoded.cpu_active = (bytes[6] & kCpuActive) != 0;
    decoded.window_valid = (bytes[6] & kWindowValid) != 0;
    decoded.sequence = read_u32(bytes + 8);
    decoded.cpu_share_centi_percent = read_u32(bytes + 12);
    decoded.cpu_wall_ms = read_u32(bytes + 16);
    decoded.cpu_off_ms = read_u32(bytes + 20);
    decoded.cpu_overrun_ms = read_u32(bytes + 24);
    decoded.cpu_deadline_misses = read_u32(bytes + 28);
    decoded.ram_requested_bytes = read_u64(bytes + 32);
    decoded.ram_allocated_bytes = read_u64(bytes + 40);
    decoded.ram_allocation_failures = read_u32(bytes + 48);
    {
        std::size_t offset = kWindowOffset;
        for (auto *v : {&decoded.window_sequence,&decoded.window_ms,&decoded.cpu_samples,
            &decoded.cpu_period_ms,&decoded.cycle_deadline_ms,&decoded.work_misses,
            &decoded.cycle_misses,&decoded.skipped_releases,&decoded.cycle_misses_total,
            &decoded.skipped_total,&decoded.max_work_off_ms,&decoded.max_cycle_overrun_ms,
            &decoded.runqueue_ms,&decoded.max_runqueue_ms,&decoded.phase_late_ms,
            &decoded.guest_steal_centi_percent,&decoded.max_release_late_ms}) { *v = read_u32(bytes+offset); offset += 4; }
        if (decoded.window_valid && (!decoded.cpu_period_ms || !decoded.cycle_deadline_ms ||
            decoded.cycle_deadline_ms > decoded.cpu_period_ms ||
            decoded.work_misses > decoded.cpu_samples || decoded.cycle_misses > decoded.cpu_samples))
            return false;
    }
    {
        auto &m = decoded.shared_mutex; std::size_t offset = kMutexOffset;
        for (auto *v : {&m.valid,&m.available,&m.activity,&m.wait_ms,&m.max_wait_ms,&m.hold_ms,&m.max_hold_ms,
                        &m.contentions,&m.timeouts,&m.recoveries,&m.errors}) { *v = read_u32(bytes+offset); offset += 4; }
        if (m.valid > 1 || m.available > 1 || m.activity > 2) return false;
    }
    message = decoded;
    return true;
}

} // namespace demo_health
