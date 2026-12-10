#pragma once

#include "demo-mutex-metrics.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

// Demo-only SOME/IP health field shared by Multimedia, Engine and multimedia-client.
// v2 extends the 48-byte v1 prefix with windowed CPU telemetry.
// v3 extends v2 with independent shared-mutex diagnostics.
// Decode v1/v2 for sensors and older peers; encode v1 when no window is available.
// Unknown means the corresponding demo has not reported any measurement.
namespace demo_health {

enum class Level : std::uint8_t {
    Unknown = 0,
    Normal = 1,
    Degraded = 2,
    Failed = 3
};

constexpr std::uint8_t kVersion = 1; // legacy prefix
constexpr std::uint8_t kWindowVersion = 2;
constexpr std::uint8_t kMutexVersion=3;
constexpr std::size_t kPayloadSize = 48;
constexpr std::size_t kWindowPayloadSize = 48 + 17 * 4;
constexpr std::size_t kMutexPayloadSize=kWindowPayloadSize+demo_mutex::kWords*4;
constexpr std::uint32_t kUnknown = 0xffffffffu;
constexpr std::uint8_t kCpuMetricsValid = 0x01;
constexpr std::uint8_t kRamMetricsValid = 0x02;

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
    const bool mutex=message.window_valid && message.shared_mutex.valid;
    bytes.reserve(mutex?kMutexPayloadSize:message.window_valid?kWindowPayloadSize:kPayloadSize);
    bytes.push_back(mutex?kMutexVersion:message.window_valid?kWindowVersion:kVersion);
    bytes.push_back(static_cast<std::uint8_t>(message.cpu));
    bytes.push_back(static_cast<std::uint8_t>(message.ram));
    bytes.push_back(static_cast<std::uint8_t>(
            (message.cpu_metrics_valid ? kCpuMetricsValid : 0) |
            (message.ram_metrics_valid ? kRamMetricsValid : 0) |
            (message.window_valid && message.cpu_active ? 4 : 0)));
    write_u32(bytes, message.sequence);
    write_u32(bytes, message.cpu_share_centi_percent);
    write_u32(bytes, message.cpu_wall_ms);
    write_u32(bytes, message.cpu_off_ms);
    write_u32(bytes, message.cpu_overrun_ms);
    write_u32(bytes, message.cpu_deadline_misses);
    write_u64(bytes, message.ram_requested_bytes);
    write_u64(bytes, message.ram_allocated_bytes);
    write_u32(bytes, message.ram_allocation_failures);
    if (message.window_valid) {
        for (auto v : {message.window_sequence,message.window_ms,message.cpu_samples,
            message.cpu_period_ms,message.cycle_deadline_ms,message.work_misses,
            message.cycle_misses,message.skipped_releases,message.cycle_misses_total,
            message.skipped_total,message.max_work_off_ms,message.max_cycle_overrun_ms,
            message.runqueue_ms,message.max_runqueue_ms,message.phase_late_ms,
            message.guest_steal_centi_percent,message.max_release_late_ms}) write_u32(bytes,v);
    }
    if(mutex) {const auto &m=message.shared_mutex;
        for(auto v:{m.valid,m.available,m.activity,m.wait_ms,m.max_wait_ms,m.hold_ms,m.max_hold_ms,
                    m.contentions,m.timeouts,m.recoveries,m.errors}) write_u32(bytes,v);
    }
    return bytes;
}

inline bool decode(const std::uint8_t *bytes, std::size_t length, Message &message) {
    if (!bytes || length < kPayloadSize) return false;
    const bool mutex=bytes[0]==kMutexVersion && length==kMutexPayloadSize;
    const bool window = mutex || (bytes[0] == kWindowVersion && length == kWindowPayloadSize);
    if ((!window && (bytes[0] != kVersion || length != kPayloadSize)) ||
        bytes[1] > static_cast<std::uint8_t>(Level::Failed) ||
        bytes[2] > static_cast<std::uint8_t>(Level::Failed) ||
        (bytes[3] & ~(kCpuMetricsValid | kRamMetricsValid | (window ? 4 : 0))) != 0)
        return false;

    Message decoded;
    decoded.cpu = static_cast<Level>(bytes[1]);
    decoded.ram = static_cast<Level>(bytes[2]);
    decoded.cpu_metrics_valid = (bytes[3] & kCpuMetricsValid) != 0;
    decoded.ram_metrics_valid = (bytes[3] & kRamMetricsValid) != 0;
    decoded.sequence = read_u32(bytes + 4);
    decoded.cpu_share_centi_percent = read_u32(bytes + 8);
    decoded.cpu_wall_ms = read_u32(bytes + 12);
    decoded.cpu_off_ms = read_u32(bytes + 16);
    decoded.cpu_overrun_ms = read_u32(bytes + 20);
    decoded.cpu_deadline_misses = read_u32(bytes + 24);
    decoded.ram_requested_bytes = read_u64(bytes + 28);
    decoded.ram_allocated_bytes = read_u64(bytes + 36);
    decoded.ram_allocation_failures = read_u32(bytes + 44);
    if (window) {
        decoded.window_valid = true;
        decoded.cpu_active = (bytes[3] & 4) != 0;
        unsigned offset = 48;
        for (auto *v : {&decoded.window_sequence,&decoded.window_ms,&decoded.cpu_samples,
            &decoded.cpu_period_ms,&decoded.cycle_deadline_ms,&decoded.work_misses,
            &decoded.cycle_misses,&decoded.skipped_releases,&decoded.cycle_misses_total,
            &decoded.skipped_total,&decoded.max_work_off_ms,&decoded.max_cycle_overrun_ms,
            &decoded.runqueue_ms,&decoded.max_runqueue_ms,&decoded.phase_late_ms,
            &decoded.guest_steal_centi_percent,&decoded.max_release_late_ms}) { *v = read_u32(bytes+offset); offset += 4; }
        if (!decoded.cpu_period_ms || !decoded.cycle_deadline_ms ||
            decoded.cycle_deadline_ms > decoded.cpu_period_ms ||
            decoded.work_misses > decoded.cpu_samples || decoded.cycle_misses > decoded.cpu_samples)
            return false;
    }
    if(mutex) {
        auto &m=decoded.shared_mutex; unsigned offset=kWindowPayloadSize;
        for(auto *v:{&m.valid,&m.available,&m.activity,&m.wait_ms,&m.max_wait_ms,&m.hold_ms,&m.max_hold_ms,
                     &m.contentions,&m.timeouts,&m.recoveries,&m.errors}) {*v=read_u32(bytes+offset);offset+=4;}
        if(m.valid!=1 || m.available>1 || m.activity>2) return false;
    }
    message = decoded;
    return true;
}

} // namespace demo_health
