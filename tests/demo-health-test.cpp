#include "demo-health.hpp"
#include "engine-memory.hpp"
#include "mm-client-state.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

using namespace std::literals::chrono_literals;

int main() {
    demo_health::Message outgoing;
    outgoing.cpu = demo_health::Level::Degraded;
    outgoing.ram = demo_health::Level::Failed;
    outgoing.cpu_metrics_valid = true;
    outgoing.ram_metrics_valid = true;
    outgoing.sequence = 0x01020304;
    outgoing.cpu_share_centi_percent = 3175;
    outgoing.cpu_wall_ms = 945;
    outgoing.cpu_off_ms = 645;
    outgoing.cpu_overrun_ms = 605;
    outgoing.cpu_deadline_misses = 15;
    outgoing.ram_requested_bytes = 8ULL * 1024 * 1024 * 1024;
    outgoing.ram_allocated_bytes = 0;
    outgoing.ram_allocation_failures = 3;

    auto wire = demo_health::encode(outgoing);
    assert(wire.size() == demo_health::kPayloadSize);
    assert(demo_health::kPayloadSize == 164 && demo_health::read_u32(wire.data()) == 0x41544831u);
    assert(wire[8] == 1 && wire[9] == 2 && wire[10] == 3 && wire[11] == 4);
    demo_health::Message incoming;
    assert(demo_health::decode(wire.data(), wire.size(), incoming));
    assert(incoming.sequence == outgoing.sequence);
    assert(incoming.cpu == outgoing.cpu);
    assert(incoming.ram == outgoing.ram);
    assert(incoming.cpu_share_centi_percent == 3175);
    assert(incoming.cpu_overrun_ms == 605);
    assert(incoming.ram_requested_bytes == outgoing.ram_requested_bytes);
    assert(incoming.ram_allocation_failures == 3);
    assert(!demo_health::decode(wire.data(), wire.size() - 1, incoming));
    assert(!demo_health::decode(nullptr, wire.size(), incoming));
    assert(!incoming.window_valid && !incoming.shared_mutex.valid);
    assert(demo_health::encode(incoming) == wire);
    for (auto size : {48u,116u,160u}) {
        std::vector<std::uint8_t> obsolete(size,0);
        obsolete[0] = size == 48 ? 1 : size == 116 ? 2 : 3;
        assert(!demo_health::decode(obsolete.data(),obsolete.size(),incoming));
    }
    auto extra = wire; extra.push_back(0);
    assert(!demo_health::decode(extra.data(),extra.size(),incoming));
    auto invalid = wire; invalid[0] = 0;
    assert(!demo_health::decode(invalid.data(),invalid.size(),incoming));
    invalid = wire; invalid[4] = 99;
    assert(!demo_health::decode(invalid.data(),invalid.size(),incoming));
    invalid = wire; invalid[6] = 0x80;
    assert(!demo_health::decode(invalid.data(),invalid.size(),incoming));
    invalid = wire; invalid[6] |= demo_health::kCpuActive;
    assert(!demo_health::decode(invalid.data(),invalid.size(),incoming));
    invalid = wire; invalid[6] |= demo_health::kWindowValid;
    assert(!demo_health::decode(invalid.data(),invalid.size(),incoming));
    invalid = wire; invalid[7] = 1;
    assert(!demo_health::decode(invalid.data(),invalid.size(),incoming));

    mm_ui::ClientState client;
    client.engine_availability(true);
    assert(client.engine.cpu.state == mm_ui::Health::Unknown);
    assert(client.engine.ram.state == mm_ui::Health::Unknown);
    client.engine_health_event(outgoing);
    assert(client.engine.cpu.state == mm_ui::Health::Degraded);
    assert(client.engine.ram.state == mm_ui::Health::Failed);
    assert(client.engine.cpu.source == mm_ui::Evidence::Telemetry);
    assert(client.engine.ram.source == mm_ui::Evidence::Telemetry);
    assert(client.engine.cpu_metrics.available);
    assert(client.engine.cpu_metrics.cpu_share_percent == 31.75);
    assert(client.engine.cpu_metrics.deadline_overrun_ms == 605.0);
    assert(client.engine.ram_metrics.requested_bytes == outgoing.ram_requested_bytes);
    assert(client.engine.ram_metrics.allocation_failures == 3);
    assert(client.engine_health_sequence == outgoing.sequence);

    client.refresh_engine_health(client.engine_health_at + 5s);
    assert(client.engine.communication == mm_ui::Communication::Stale);
    assert(client.engine.cpu.state == mm_ui::Health::Unknown);
    assert(client.engine.ram.state == mm_ui::Health::Unknown);

    outgoing.cpu = demo_health::Level::Normal;
    outgoing.ram = demo_health::Level::Normal;
    outgoing.cpu_overrun_ms = 0;
    outgoing.ram_allocated_bytes = outgoing.ram_requested_bytes;
    client.engine_health_event(outgoing);
    assert(client.engine.cpu.state == mm_ui::Health::Normal);
    assert(client.engine.ram.state == mm_ui::Health::Normal);
    assert(client.engine.communication == mm_ui::Communication::Receiving);

    client.engine_availability(false);
    assert(client.engine.cpu.state == mm_ui::Health::Unknown);
    assert(client.engine.ram.state == mm_ui::Health::Unknown);
    assert(!client.engine_health_seen);
    client.engine_health_event(outgoing);
    assert(client.engine.cpu.state == mm_ui::Health::Unknown);

    client.sensor_availability(true);
    client.sensor_message_event();
    assert(client.sensors.communication == mm_ui::Communication::Receiving);
    client.sensors_health_event(outgoing);
    assert(client.sensors.cpu.state == mm_ui::Health::Normal);
    assert(client.sensors.ram.state == mm_ui::Health::Normal);
    assert(client.sensors_health_sequence == outgoing.sequence);
    assert(client.sensors.cpu_metrics.available);
    client.refresh_sensors_health(client.sensors_health_at + 5s);
    assert(client.sensors.communication == mm_ui::Communication::Stale);
    assert(client.sensors.cpu.state == mm_ui::Health::Unknown);
    client.sensor_message_event();
    assert(client.sensors.communication == mm_ui::Communication::Stale);
    client.sensors_health_event(outgoing);
    assert(client.sensors.communication == mm_ui::Communication::Receiving);
    client.sensor_availability(false);
    assert(!client.sensors_health_seen);
    assert(client.sensors.cpu.state == mm_ui::Health::Unknown);

    // RAM warning lasts a minimum of 15 seconds, even after recovery.
    engine_demo::demo_ram_warning_state warning;
    const auto start = engine_demo::demo_ram_warning_state::clock::now();
    warning.record_failure(start);
    warning.clear_allocation_failure();
    assert(warning.active(start + 14s));
    assert(!warning.active(start + 15s));
    warning.record_failure(start + 10s);
    warning.clear_allocation_failure();
    assert(warning.active(start + 20s));
    assert(!warning.active(start + 25s));

    // Exercise resident allocation and release separately.
    engine_demo::demo_ram_buffer buffer;
    std::string reason;
    std::uint64_t rolled_back = 0;
    if (engine_demo::demo_ram_has_capacity(16384, reason)) {
        assert(buffer.acquire(16384, reason, rolled_back));
        assert(rolled_back == 0);
        buffer.release();
    }
    // The large request must be rejected without touching memory.
    reason.clear();
    assert(!buffer.acquire(1024ULL * 1024 * 1024 * 1024, reason, rolled_back));
    assert(!reason.empty());
    buffer.release();

    std::cout << "demo health protocol, UI state and RAM warning tests passed\n";
}
