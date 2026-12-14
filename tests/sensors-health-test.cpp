#include "sensors-health.hpp"
#include "demo-health.hpp"
#include "controller-health-diagnostics.hpp"

#include <cassert>
#include <chrono>
#include <iostream>

using namespace std::chrono_literals;
int main() {
    const auto t = std::chrono::steady_clock::time_point{} + 10s;
    sensors_health::Tracker tracker(t, 1000000000ULL);
    const auto first = tracker.sample(t + 1s, 1050000000ULL, 6200);
    assert(first.cpu_metrics_valid && first.ram_metrics_valid);
    assert(first.cpu_share_centi_percent == 500);
    assert(first.cpu_wall_ms == 1000);
    assert(first.cpu_off_ms == 950);
    assert(first.cpu_deadline_misses == 0);
    assert(first.cpu == demo_health::Level::Normal);
    assert(first.ram_allocated_bytes == 6200);
    tracker.frame_finished(120ms, 100ms);
    tracker.frame_finished(130ms, 100ms);
    auto second = tracker.sample(t + 2s, 1250000000ULL, 8200);
    assert(second.sequence == first.sequence + 1);
    assert(second.cpu_share_centi_percent == 2000);
    assert(second.cpu_overrun_ms == 30);
    assert(second.cpu_deadline_misses == 2);
    assert(second.cpu == demo_health::Level::Degraded);
    demo_health::Message decoded;
    const auto wire = demo_health::encode(second);
    assert(wire.size() == demo_health::kPayloadSize);
    assert(demo_health::decode(wire.data(), wire.size(), decoded));
    assert(decoded.cpu_metrics_valid && decoded.ram_metrics_valid);
    assert(!decoded.window_valid && !decoded.cpu_active && !decoded.shared_mutex.valid);
    assert(decoded.cpu_deadline_misses == 2);
    // The controller forwards real worker share without inventing a job window.
    controller::CpuDiagnostics diagnostics;
    diagnostics.window_valid=1; diagnostics.samples=42;
    controller::update_basic_cpu_diagnostics(diagnostics,decoded);
    assert(!diagnostics.window_valid && diagnostics.samples==0);
    assert(diagnostics.share==decoded.cpu_share_centi_percent);
    assert(diagnostics.cpu_level==static_cast<unsigned>(decoded.cpu));
    assert(diagnostics.ram_level==static_cast<unsigned>(decoded.ram));
    controller::Snapshot snapshot, roundtrip;
    snapshot.nodes[3].cpu=diagnostics;
    auto snapshot_wire=controller::encode(snapshot);
    assert(controller::decode_snapshot(snapshot_wire.data(),snapshot_wire.size(),roundtrip));
    assert(!roundtrip.nodes[3].cpu.window_valid);
    assert(roundtrip.nodes[3].cpu.share==decoded.cpu_share_centi_percent);
    decoded.cpu_metrics_valid=false;
    controller::update_basic_cpu_diagnostics(diagnostics,decoded);
    assert(diagnostics.share==0xffffffffu);

    assert(decoded.ram_allocated_bytes == 8200);
    const auto third = tracker.sample(t + 3s, 1250000000ULL, 0);
    assert(third.cpu == demo_health::Level::Normal);
    assert(third.cpu_deadline_misses == 2);
    assert(third.cpu_overrun_ms == 0);
    assert(third.ram_allocated_bytes == 0);
    std::cout << "sensors real-worker health sampling passed\n";
}
