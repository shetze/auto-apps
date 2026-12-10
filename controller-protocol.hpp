#pragma once
// Auto-apps demo controller protocol. All fields are network-order u32.
// Fixed-size, versioned and bounded so SOME/IP callbacks never interpret text
// as commands or filesystem paths.
#include "demo-mutex-metrics.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace controller {
using Bytes = std::vector<std::uint8_t>;
constexpr std::uint32_t kMagic = 0x41544331u; // ATC1
constexpr std::uint32_t kVersion = 1;
constexpr std::size_t kNodeCount = 4;
enum class Target : std::uint32_t { Qm = 0, Engine = 1, Multimedia = 2, Sensors = 3, Controller = 4 };
enum class Knob : std::uint32_t {
    MemoryMax = 1, CpuWeight = 2, Affinity = 3,
    DemoCpu = 4, DemoRam = 5, DemoMutex = 6, RtPriority = 7, AutoLoad = 8, SharedMutex = 9
};
enum class Status : std::uint32_t {
    Ok = 0, Invalid = 1, Unavailable = 2, Denied = 3, Failed = 4,
    Pending = 5, Unsupported = 6, Unknown = 7, Timeout = 8
};
// value: QM MemoryMax is a percentage (never >40); per-service MemoryMax
// and DemoRam are MiB; Affinity is CPU mask bits 0..31, 0 means inherited.
struct Command {
    std::uint32_t serial = 0;
    Target target = Target::Qm;
    Knob knob = Knob::CpuWeight;
    std::uint32_t value = 0;
    Status status = Status::Ok;
};
inline void put(Bytes &b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>(v >> 24));
    b.push_back(static_cast<std::uint8_t>(v >> 16));
    b.push_back(static_cast<std::uint8_t>(v >> 8));
    b.push_back(static_cast<std::uint8_t>(v));
}
inline std::uint32_t get(const std::uint8_t *p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
           (std::uint32_t(p[2]) << 8) | std::uint32_t(p[3]);
}
inline Bytes encode(const Command &c) {
    Bytes b;
    put(b, kMagic); put(b, kVersion); put(b, c.serial);
    put(b, static_cast<std::uint32_t>(c.target));
    put(b, static_cast<std::uint32_t>(c.knob));
    put(b, c.value); put(b, static_cast<std::uint32_t>(c.status));
    return b;
}
inline bool decode(const std::uint8_t *p, std::size_t n, Command &c) {
    if (!p || n != 28 || get(p) != kMagic || get(p + 4) != kVersion ||
        get(p + 12) > 4 || get(p + 16) < 1 || get(p + 16) > 9 ||
        (get(p + 12) == 4) != (get(p + 16) == 8) ||
        get(p + 24) > 8) return false;
    c.serial = get(p + 8); c.target = static_cast<Target>(get(p + 12));
    c.knob = static_cast<Knob>(get(p + 16)); c.value = get(p + 20);
    c.status = static_cast<Status>(get(p + 24));
    return true;
}
inline bool valid(const Command &c) {
    const auto t = c.target;
    const auto k = c.knob;
    const auto v = c.value;
    // Controller-local switch: not a fifth resource node or agent command.
    if (t == Target::Controller || k == Knob::AutoLoad)
        return t == Target::Controller && k == Knob::AutoLoad && v <= 1;
    if (static_cast<std::uint32_t>(t) >= kNodeCount) return false;
    switch (k) {
    case Knob::AutoLoad: return false;
    case Knob::MemoryMax:
        return t == Target::Qm ? v >= 20 && v <= 40 : v == 0 || (v >= 64 && v <= 4096);
    // 0 is the systemd special value CPUWeight=idle, below numeric 1.
    case Knob::CpuWeight: return v <= 10000 && (t != Target::Qm || v <= 100);
    case Knob::Affinity: return true; // checked against available cpuset on host
    case Knob::DemoCpu: return t != Target::Qm && v <= (t == Target::Sensors ? 300u : 2000u);
    case Knob::DemoRam: return t != Target::Qm && v <= 1024;
    case Knob::DemoMutex: return t != Target::Qm && v <= 1;
    case Knob::SharedMutex: return (t == Target::Engine || t == Target::Multimedia) && v <= 2;
    case Knob::RtPriority: return t != Target::Qm && v <= 5;
    }
    return false;
}
// Read-only resource batch, distinct from the fixed-size tuning command.
// A query cannot carry values or a write operation.
constexpr std::uint32_t kResourceMagic = 0x41545231u; // ATR1
struct ResourceQuery { std::uint32_t serial = 0; Target target = Target::Qm; };
struct ResourceReply {
    ResourceQuery query;
    std::array<std::uint32_t,3> values{{0xffffffffu,0xffffffffu,0xffffffffu}};
    std::array<Status,3> statuses{{Status::Unavailable,Status::Unavailable,Status::Unavailable}};
    std::uint32_t parent_mask = 0xffffffffu;
};
inline Bytes encode(const ResourceQuery &q) {
    Bytes b; put(b,kResourceMagic); put(b,q.serial); put(b,static_cast<std::uint32_t>(q.target)); return b;
}
inline bool decode_resource_query(const std::uint8_t *p, std::size_t n, ResourceQuery &q) {
    if (!p || n != 12 || get(p) != kResourceMagic || get(p+8) > 3) return false;
    q = {get(p+4),static_cast<Target>(get(p+8))}; return true;
}
inline Bytes encode(const ResourceReply &r) {
    auto b = encode(r.query);
    for (auto v : r.values) put(b,v);
    for (auto v : r.statuses) put(b,static_cast<std::uint32_t>(v));
    put(b,r.parent_mask); return b;
}
inline bool decode_resource_reply(const std::uint8_t *p, std::size_t n, ResourceReply &r) {
    ResourceReply out;
    if (n != 40 || !decode_resource_query(p,12,out.query)) return false;
    for (unsigned i=0;i<3;++i) {
        out.values[i] = get(p+12+4*i);
        auto status = get(p+24+4*i);
        if (status > static_cast<std::uint32_t>(Status::Timeout)) return false;
        out.statuses[i] = static_cast<Status>(status);
    }
    out.parent_mask = get(p+36);
    r = out; return true;
}
// All values are windowed observations, except the explicitly cumulative
// counters. UINT32_MAX means unavailable. Sensors retain legacy telemetry.
struct CpuDiagnostics {
    std::uint32_t cpu_level=0, ram_level=0, window_valid=0, active=0;
    std::uint32_t window_ms=0, period_ms=0, deadline_ms=0, samples=0;
    std::uint32_t share=0xffffffffu, off_ms=0xffffffffu, max_off_ms=0xffffffffu;
    std::uint32_t runqueue_ms=0xffffffffu, max_runqueue_ms=0xffffffffu;
    std::uint32_t work_misses=0, work_total=0, max_work_overrun_ms=0;
    std::uint32_t cycle_misses=0, cycle_total=0, max_cycle_overrun_ms=0;
    std::uint32_t skipped=0, skipped_total=0, phase_late_ms=0xffffffffu, steal=0xffffffffu;
    std::uint32_t rate_tenths=0xffffffffu, coverage_ms=0, max_release_late_ms=0xffffffffu;
};
constexpr std::size_t kCpuDiagnosticWords=26;
inline void put_diagnostics(Bytes &b,const CpuDiagnostics &d) {
    for (auto v : {d.cpu_level,d.ram_level,d.window_valid,d.active,d.window_ms,d.period_ms,
        d.deadline_ms,d.samples,d.share,d.off_ms,d.max_off_ms,d.runqueue_ms,d.max_runqueue_ms,
        d.work_misses,d.work_total,d.max_work_overrun_ms,d.cycle_misses,d.cycle_total,
        d.max_cycle_overrun_ms,d.skipped,d.skipped_total,d.phase_late_ms,d.steal,d.rate_tenths,d.coverage_ms,d.max_release_late_ms}) put(b,v);
}
inline bool get_diagnostics(const std::uint8_t *p,CpuDiagnostics &d) {
    for (auto *v : {&d.cpu_level,&d.ram_level,&d.window_valid,&d.active,&d.window_ms,&d.period_ms,
        &d.deadline_ms,&d.samples,&d.share,&d.off_ms,&d.max_off_ms,&d.runqueue_ms,&d.max_runqueue_ms,
        &d.work_misses,&d.work_total,&d.max_work_overrun_ms,&d.cycle_misses,&d.cycle_total,
        &d.max_cycle_overrun_ms,&d.skipped,&d.skipped_total,&d.phase_late_ms,&d.steal,&d.rate_tenths,&d.coverage_ms,&d.max_release_late_ms}) { *v=get(p); p+=4; }
    return d.cpu_level<=3 && d.ram_level<=3 && d.window_valid<=1 && d.active<=1 &&
        (!d.window_valid || (d.period_ms && d.deadline_ms && d.deadline_ms<=d.period_ms));
}
struct Node {
    std::uint32_t available = 0; // service availability / QM unit accessible
    std::uint32_t health = 0; // 0 unknown, 1 normal, 2 degraded, 3 failed, 4 stale
    std::uint32_t age_ms = 0xffffffffu;
    std::array<std::uint32_t, 8> values{{0xffffffffu, 0xffffffffu, 0xffffffffu,
                                         0xffffffffu, 0xffffffffu, 0xffffffffu,
                                         0xffffffffu, 0xffffffffu}};
    // Status of each individual knob. Unknown until first read; Timeout for
    // an unanswered GET, Unavailable for an unreachable provider.
    std::array<Status, 8> statuses{{Status::Unknown, Status::Unknown,
           Status::Unknown, Status::Unknown, Status::Unknown,
           Status::Unknown, Status::Unknown, Status::Unknown}};
    std::uint32_t parent_mask=0xffffffffu;
    CpuDiagnostics cpu;
    demo_mutex::Metrics shared_mutex;
};
struct Snapshot {
    std::uint32_t sequence = 0;
    std::array<Node, kNodeCount> nodes{};
    Command last{};
    std::uint32_t automatic = 0; // successful auto intervention count
    std::uint32_t tuning_enabled = 0;
    // Snapshot v3 adds closed-loop mitigation provenance. Baseline/current
    // are synthetic Multimedia CPU milliseconds; 0xffffffff means unknown.
    std::uint32_t auto_restores = 0;
    std::uint32_t auto_baseline = 0xffffffffu;
    std::uint32_t auto_current = 0xffffffffu;
    std::uint32_t auto_pending = 0;      // 0 none, 1 reduce, 2 restore
    std::uint32_t auto_last_reason = 0;  // see controller_auto::Reason
    std::uint32_t auto_last_from = 0xffffffffu;
    std::uint32_t auto_last_to = 0xffffffffu;
    std::uint32_t auto_enabled = 0; // 0 off, 1 on, UINT32_MAX for legacy snapshots
};
// ATC5 appends the independent policy switch to ATC4. ATC6 appends shared
// mutex fields. The ATC1 command layout is unchanged; Controller/AutoLoad
// remains controller-local. Older snapshots leave absent fields unknown.
constexpr std::uint32_t kLegacySnapshotMagic=0x41544333u;
constexpr std::size_t kLegacySnapshotBytes=8+kNodeCount*68+28+8+28;
constexpr std::uint32_t kV4SnapshotMagic = 0x41544334u; // ATC4
constexpr std::size_t kV4SnapshotBytes = kLegacySnapshotBytes+kNodeCount*(4+kCpuDiagnosticWords*4);
constexpr std::uint32_t kV5SnapshotMagic = 0x41544335u;
constexpr std::size_t kV5SnapshotBytes = kV4SnapshotBytes+4;
// ATC6 preserves the entire ATC5 prefix, then adds a knob slot and mutex metrics per node.
constexpr std::uint32_t kSnapshotMagic = 0x41544336u;
constexpr std::size_t kSnapshotBytes = kV5SnapshotBytes+kNodeCount*(2+demo_mutex::kWords)*4;
inline Bytes encode(const Snapshot &s) {
    Bytes b; b.reserve(kSnapshotBytes);
    put(b, kSnapshotMagic); put(b, s.sequence);
    for (const auto &n : s.nodes) {
        put(b, n.available); put(b, n.health); put(b, n.age_ms);
        for (unsigned k=0;k<7;++k) put(b,n.values[k]);
        for (unsigned k=0;k<7;++k) put(b,static_cast<std::uint32_t>(n.statuses[k]));
        put(b,n.parent_mask); put_diagnostics(b,n.cpu);
    }
    const auto last = encode(s.last);
    b.insert(b.end(), last.begin(), last.end());
    put(b, s.automatic); put(b, s.tuning_enabled);
    put(b, s.auto_restores); put(b, s.auto_baseline);
    put(b, s.auto_current); put(b, s.auto_pending);
    put(b, s.auto_last_reason); put(b, s.auto_last_from); put(b, s.auto_last_to);
    put(b,s.auto_enabled);
    for (const auto &n:s.nodes) {
        put(b,n.values[7]); put(b,static_cast<std::uint32_t>(n.statuses[7]));
        const auto &m=n.shared_mutex;
        for(auto v:{m.valid,m.available,m.activity,m.wait_ms,m.max_wait_ms,m.hold_ms,m.max_hold_ms,
                    m.contentions,m.timeouts,m.recoveries,m.errors}) put(b,v);
    }
    return b;
}
inline bool decode_snapshot(const std::uint8_t *p, std::size_t size, Snapshot &s) {
    if (!p || size < 8) return false;
    const bool v6 = size == kSnapshotBytes && get(p) == kSnapshotMagic;
    const bool v5 = v6 || (size == kV5SnapshotBytes && get(p) == kV5SnapshotMagic);
    const bool extended = v5 || (size == kV4SnapshotBytes && get(p) == kV4SnapshotMagic);
    if (!extended && !(size == kLegacySnapshotBytes && get(p)==kLegacySnapshotMagic)) return false;
    Snapshot parsed;
    parsed.sequence = get(p + 4);
    std::size_t pos = 8;
    for (auto &n : parsed.nodes) {
        n.available = get(p + pos); pos += 4;
        n.health = get(p + pos); pos += 4;
        n.age_ms = get(p + pos); pos += 4;
        if (n.available > 1 || n.health > 4) return false;
        for (unsigned k=0;k<7;++k) { n.values[k] = get(p + pos); pos += 4; }
        for (unsigned k=0;k<7;++k) {
            auto &status=n.statuses[k];
            const auto raw = get(p + pos); pos += 4;
            if (raw > static_cast<std::uint32_t>(Status::Timeout)) return false;
            status = static_cast<Status>(raw);
        }
        if (extended) {
            n.parent_mask=get(p+pos); pos+=4;
            if (!get_diagnostics(p+pos,n.cpu)) return false;
            pos+=kCpuDiagnosticWords*4;
        }
    }
    if (!decode(p + pos, 28, parsed.last)) return false;
    pos += 28;
    parsed.automatic = get(p + pos); pos += 4;
    parsed.tuning_enabled = get(p + pos); pos += 4;
    parsed.auto_restores = get(p + pos); pos += 4;
    parsed.auto_baseline = get(p + pos); pos += 4;
    parsed.auto_current = get(p + pos); pos += 4;
    parsed.auto_pending = get(p + pos); pos += 4;
    parsed.auto_last_reason = get(p + pos); pos += 4;
    parsed.auto_last_from = get(p + pos); pos += 4;
    parsed.auto_last_to = get(p + pos); pos += 4;
    parsed.auto_enabled = v5 ? get(p+pos) : 0xffffffffu;
    if (parsed.auto_pending > 2 || parsed.auto_last_reason > 5 ||
        parsed.tuning_enabled > 1 || (v5 && parsed.auto_enabled > 1)) return false;
    if(v6) {
        pos+=4;
        for(auto &n:parsed.nodes) {
            n.values[7]=get(p+pos);pos+=4;auto status=get(p+pos);pos+=4;
            if((n.values[7]>2 && n.values[7]!=0xffffffffu) || status>8) return false;
            n.statuses[7]=static_cast<Status>(status);
            auto &m=n.shared_mutex;
            for(auto *v:{&m.valid,&m.available,&m.activity,&m.wait_ms,&m.max_wait_ms,&m.hold_ms,&m.max_hold_ms,
                         &m.contentions,&m.timeouts,&m.recoveries,&m.errors}) {*v=get(p+pos);pos+=4;}
            if(m.valid>1 || m.available>1 || m.activity>2) return false;
        }
    }
    s = parsed; return true;
}
// AutoLoad is controller-local; the eighth resource slot belongs to SharedMutex.
inline std::size_t index(Knob k) { return k==Knob::SharedMutex?7u:static_cast<std::size_t>(k)-1u; }
inline Knob knob_at(unsigned k) { return k==7?Knob::SharedMutex:static_cast<Knob>(k+1); }
inline unsigned knob_count(unsigned target) { return target==0?3:target==3?7:8; }
inline const char *target_name(Target t) {
    switch (t) {
    case Target::Qm: return "QM partition";
    case Target::Engine: return "Engine";
    case Target::Multimedia: return "Multimedia";
    case Target::Sensors: return "Sensors";
    case Target::Controller: return "Controller";
    }
    return "Unknown";
}
inline const char *knob_name(Knob k) {
    switch (k) {
    case Knob::MemoryMax: return "Memory max";
    case Knob::CpuWeight: return "CPU weight";
    case Knob::Affinity: return "CPU affinity";
    case Knob::DemoCpu: return "Demo CPU ms";
    case Knob::DemoRam: return "Demo RAM MiB";
    case Knob::DemoMutex: return "Local mutex";
    case Knob::SharedMutex: return "Shared mutex";
    case Knob::RtPriority: return "RT priority";
    case Knob::AutoLoad: return "Automatic load";
    }
    return "Unknown";
}
inline const char *status_name(Status s) {
    switch (s) {
    case Status::Ok: return "APPLIED";
    case Status::Invalid: return "INVALID";
    case Status::Unavailable: return "OFFLINE";
    case Status::Denied: return "DENIED";
    case Status::Failed: return "FAILED";
    case Status::Pending: return "PENDING";
    case Status::Unsupported: return "UNSUPPORTED";
    case Status::Unknown: return "UNKNOWN";
    case Status::Timeout: return "TIMEOUT";
    }
    return "UNKNOWN";
}
} // namespace controller
