#pragma once

#include "controller-protocol.hpp"
#include "demo-health.hpp"

namespace controller {
// Basic health and actual worker CPU share exist independently of a synthetic
// job window (notably for Sensors). A missing window invalidates old job-only
// statistics, but it does not invalidate a real CPU sample.
inline void update_basic_cpu_diagnostics(CpuDiagnostics &d, const demo_health::Message &data) {
    if (!data.window_valid) {
        d=CpuDiagnostics{};
        d.share=data.cpu_metrics_valid?data.cpu_share_centi_percent:0xffffffffu;
    }
    d.cpu_level=static_cast<std::uint32_t>(data.cpu);
    d.ram_level=static_cast<std::uint32_t>(data.ram);
}
} // namespace controller
