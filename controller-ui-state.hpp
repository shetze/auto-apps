#pragma once
#include "controller-protocol.hpp"
#include "controller-auto-policy.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace controller_ui {
// Unsupported measurements are not faults and must not be confused with
// temporarily missing or stale telemetry.
enum class Diagnostic { BasicHealth, WorkerShare, JobWindow, SharedMutex };
inline bool diagnostic_supported(controller::Target target, Diagnostic metric) {
    using T=controller::Target;
    if (target==T::Qm || target==T::Controller) return false;
    if (metric==Diagnostic::BasicHealth || metric==Diagnostic::WorkerShare) return true;
    return target==T::Engine || target==T::Multimedia;
}
inline bool diagnostic_fresh(const controller::Node &n, bool online, bool fresh) {
    return online && fresh && n.available && n.health!=4 && n.age_ms!=0xffffffffu;
}
struct Row { controller::Target target; controller::Knob knob; int step; };
inline const std::vector<Row> &rows() {
    static const std::vector<Row> items = [] {
        std::vector<Row> r;
        for (auto t : {controller::Target::Qm, controller::Target::Engine,
                       controller::Target::Multimedia, controller::Target::Sensors}) {
            r.push_back({t, controller::Knob::MemoryMax, t == controller::Target::Qm ? 5 : 128});
            r.push_back({t, controller::Knob::CpuWeight, t == controller::Target::Qm ? 10 : 100});
            r.push_back({t, controller::Knob::Affinity, 1});
            if (t != controller::Target::Qm) {
                r.push_back({t, controller::Knob::DemoCpu, 5});
                r.push_back({t, controller::Knob::DemoRam, 64});
                r.push_back({t, controller::Knob::DemoMutex, 1});
                r.push_back({t, controller::Knob::RtPriority, 1});
                if(t==controller::Target::Engine || t==controller::Target::Multimedia)
                    r.push_back({t,controller::Knob::SharedMutex,1});
            }
        }
        return r;
    }();
    return items;
}
inline std::uint32_t current(const controller::Snapshot &s, Row row) {
    return s.nodes[static_cast<std::size_t>(row.target)].values[controller::index(row.knob)];
}
inline std::uint32_t adjust(Row row, std::uint32_t value, int dir,
                            std::uint32_t parent_mask=0xffffffffu, unsigned period_ms=0) {
    if (value == 0xffffffffu) value = 0;
    if (row.knob == controller::Knob::CpuWeight && value == 0xfffffffeu) value = 100;
    if (row.knob == controller::Knob::DemoMutex) return value ? 0u : 1u;
    if (row.knob == controller::Knob::SharedMutex) return static_cast<std::uint32_t>(std::max(0,std::min(2,static_cast<int>(value)+dir)));
    if (row.knob == controller::Knob::Affinity) {
        // Include each available single CPU (notably 0x2), cumulative
        // masks, current valid mask and inherited=0. The native agent
        // still checks the current parent's effective cpuset before SET.
        const auto available=parent_mask==0xffffffffu?0xffffu:parent_mask;
        std::vector<std::uint32_t> presets{0};
        std::uint32_t cumulative=0;
        for (unsigned i=0;i<32;++i) {
            const auto bit=std::uint32_t{1}<<i;
            if (!(available&bit)) continue;
            presets.push_back(bit); cumulative|=bit; presets.push_back(cumulative);
        }
        if (!(value&~available)) presets.push_back(value);
        std::sort(presets.begin(),presets.end());
        presets.erase(std::unique(presets.begin(),presets.end()),presets.end());
        auto it=std::lower_bound(presets.begin(),presets.end(),value);
        auto index=static_cast<int>(it-presets.begin());
        if (it!=presets.end() && *it==value) index+=dir;
        else if (dir<0) --index;
        index=std::max(0,std::min(static_cast<int>(presets.size())-1,index));
        return presets[index];
    }
    auto signed_value = std::int64_t(value) + dir * row.step;
    if (row.knob == controller::Knob::MemoryMax) {
        if (row.target == controller::Target::Qm)
            return static_cast<std::uint32_t>(std::max<std::int64_t>(20,
                            std::min<std::int64_t>(40, signed_value)));
        if (dir > 0 && value == 0) signed_value = 128;
        return static_cast<std::uint32_t>(std::max<std::int64_t>(0,
                            std::min<std::int64_t>(4096, signed_value)));
    }
    if (row.knob == controller::Knob::CpuWeight) {
        // 0 means idle and sits immediately below 1. Respect a larger UI
        // step above 1 but never skip the boundary on the way down.
        if (dir > 0 && value == 0) return 1;
        if (dir < 0 && value <= static_cast<std::uint32_t>(row.step))
            return value == 0 ? 0u : (value == 1 ? 0u : 1u);
        return static_cast<std::uint32_t>(std::max<std::int64_t>(0,
                   std::min<std::int64_t>(row.target == controller::Target::Qm ? 100 : 10000,
                                          signed_value)));
    }
    const auto maxv = row.knob == controller::Knob::DemoCpu ?
                (row.target == controller::Target::Sensors ? 300 :
                   period_ms ? static_cast<int>(std::min(period_ms,2000u)) : 2000) :
            row.knob == controller::Knob::DemoRam ? 1024 : 5;
    return static_cast<std::uint32_t>(std::max<std::int64_t>(0,
                    std::min<std::int64_t>(maxv, signed_value)));
}
inline std::string format(controller::Knob knob, std::uint32_t value,
                          controller::Target target) {
    if (value == 0xffffffffu) return "--";
    if (knob == controller::Knob::CpuWeight) {
        if (value == 0) return "idle";
        if (value == 0xfffffffeu) return "default (100)";
    }
    if (knob == controller::Knob::MemoryMax) {
        if (target == controller::Target::Qm) return std::to_string(value) + "%";
        return value ? std::to_string(value) + " MiB" : "unlimited";
    }
    if (knob == controller::Knob::Affinity) {
        if (!value) return "inherited";
        std::ostringstream o; o << "0x" << std::hex << std::uppercase << value;
        return o.str();
    }
    if (knob == controller::Knob::DemoMutex) return value ? "HELD" : "FREE";
    if (knob == controller::Knob::SharedMutex) return value==0?"OFF":value==1?"BLOCKING":"TIMED";
    if (knob == controller::Knob::RtPriority) return value ?
            "FIFO " + std::to_string(value) : "SCHED_OTHER";
    return std::to_string(value);
}
} // namespace controller_ui

namespace controller_ui {
inline std::string with_status(controller::Knob knob, std::uint32_t value,
                               controller::Target target, controller::Status status) {
    if (target == controller::Target::Qm && controller::index(knob) >= 3) return "n/a";
    if (status == controller::Status::Ok) return format(knob, value, target);
    if (status == controller::Status::Pending) return "-- (PENDING)";
    if (status == controller::Status::Unknown) return "-- (UNKNOWN)";
    if (status == controller::Status::Unsupported) return "-- (N/A)";
    return "-- (" + std::string(controller::status_name(status)) + ")";
}
} // namespace controller_ui
