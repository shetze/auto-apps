#include "demo-modes.hpp"
#include "mm-client-state.hpp"
#include "mm-demo-health.hpp"
#include "sensors-client-state.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <iostream>

using namespace std::literals::chrono_literals;

int main() {
    using demo_modes::EngineMode;
    EngineMode decoded = EngineMode::Slow;
    assert(demo_modes::decode_mode(0, decoded) && decoded == EngineMode::Slow);
    assert(demo_modes::decode_mode(1, decoded) && decoded == EngineMode::Reverse);
    assert(demo_modes::decode_mode(2, decoded) && decoded == EngineMode::Fast);
    assert(demo_modes::decode_mode(3, decoded) && decoded == EngineMode::Parking);
    assert(demo_modes::decode_mode(4, decoded) && decoded == EngineMode::Halt);
    assert(!demo_modes::decode_mode(5, decoded));
    assert(!demo_modes::decode_mode(0xffffffff, decoded));
    using demo_modes::phase;
    assert(phase(0).mode == EngineMode::Reverse && phase(0).duration == 10s);
    assert(phase(1).mode == EngineMode::Slow && phase(1).duration == 15s);
    assert(phase(2).mode == EngineMode::Fast && phase(2).duration == 15s);
    assert(phase(3).mode == EngineMode::Slow && phase(3).duration == 15s);
    assert(phase(4).mode == EngineMode::Halt && phase(4).duration == 5s);
    assert(phase(0,false).mode == EngineMode::Slow && phase(0,false).duration == 10s);
    assert(phase(1,false).mode == EngineMode::Fast && phase(1,false).duration == 35s);
    assert(phase(2,false).mode == EngineMode::Slow && phase(2,false).duration == 10s);
    assert(phase(3,false).mode == EngineMode::Halt && phase(3,false).duration == 5s);
    assert(demo_modes::kCycleDuration == 60s);
    const auto t = std::chrono::steady_clock::time_point{} + 100s;
    demo_modes::ParkingCycle cycle;
    assert(cycle.parked() && cycle.mode()==EngineMode::Parking && cycle.parking_hold_requested());
    assert(!cycle.advance(t+10000s));
    assert(!cycle.set_parking_hold(true,t));
    assert(cycle.set_parking_hold(false,t));
    assert(cycle.mode()==EngineMode::Reverse && cycle.deadline()==t+10s);
    assert(!cycle.advance(t+9s));
    for (auto v : {std::make_pair(10s,EngineMode::Slow),std::make_pair(25s,EngineMode::Fast),
                   std::make_pair(40s,EngineMode::Slow),std::make_pair(55s,EngineMode::Halt),
                   std::make_pair(60s,EngineMode::Slow),std::make_pair(70s,EngineMode::Fast),
                   std::make_pair(105s,EngineMode::Slow),std::make_pair(115s,EngineMode::Halt),
                   std::make_pair(120s,EngineMode::Slow)}) {
        assert(cycle.advance(t+v.first) && cycle.mode()==v.second && !cycle.parked());
    }
    assert(cycle.advance(t+600s) && cycle.mode()==EngineMode::Slow && cycle.deadline()==t+610s);
    assert(cycle.set_parking_hold(true,t+605s));
    assert(!cycle.set_parking_hold(true,t+606s));
    assert(cycle.advance(t+655s) && cycle.parked() && cycle.mode()==EngineMode::Parking);
    assert(!cycle.advance(t+10000s));
    assert(cycle.set_parking_hold(false,t+10001s) && cycle.mode()==EngineMode::Reverse);
    demo_modes::ParkingCycle requested;
    requested.set_parking_hold(false,t); requested.set_parking_hold(true,t+2s);
    assert(requested.advance(t+55s) && requested.parked());
    requested.set_parking_hold(false,t+60s);
    assert(requested.advance(t+116s) && requested.mode()==EngineMode::Halt);
    assert(requested.set_parking_hold(true,t+116s) && requested.parked());
    requested.reset();
    assert(requested.parked() && requested.parking_hold_requested());

    assert(demo_modes::cpu_budget(400, true) == 400ms);
    assert(demo_modes::cpu_budget(400, false) == 200ms);
    assert(demo_modes::cpu_budget(1, false) == 500us);
    assert(demo_modes::cpu_period(400) == 400ms);
    assert(demo_modes::cpu_budget(400, true) / demo_modes::cpu_budget(400, false) == 2);

    demo_modes::VolumePolicy volume;
    assert(volume.current() == 50);
    volume.set_mode(EngineMode::Fast);
    assert(volume.current() == 60);
    volume.set_mode(EngineMode::Fast); // field heartbeat must not compound boosts
    assert(volume.current() == 60);
    assert(volume.change(10) == 70);
    assert(volume.base() == 60);
    volume.set_mode(EngineMode::Slow);
    assert(volume.current() == 60);
    volume.set_mode(EngineMode::Reverse);
    assert(volume.current() == 30);
    volume.set_mode(EngineMode::Slow);
    assert(volume.current() == 60);
    volume.set_mode(EngineMode::Reverse);
    assert(volume.current() == 30);
    assert(volume.change(10) == 40);
    volume.set_mode(EngineMode::Slow);
    assert(volume.current() == 40);
    volume.set_mode(EngineMode::Fast);
    assert(volume.current() == 50);
    volume.set_mode(EngineMode::Slow);
    assert(volume.current() == 40);
    demo_modes::VolumePolicy cap(95);
    cap.set_mode(EngineMode::Fast);
    assert(cap.current() == 100);
    cap.set_mode(EngineMode::Slow);
    assert(cap.current() == 95);
    cap.change(-200);
    assert(cap.current() == 0);

    assert(demo_modes::fast_warning(EngineMode::Fast, true));
    assert(!demo_modes::fast_warning(EngineMode::Fast, false));
    assert(!demo_modes::fast_warning(EngineMode::Slow, true));
    assert(demo_modes::media_load(true, false, EngineMode::Slow));
    assert(demo_modes::media_load(false, true, EngineMode::Reverse));
    assert(!demo_modes::media_load(false, false, EngineMode::Slow));
    assert(!demo_modes::media_load(true, false, EngineMode::Fast));

    mm_ui::ClientState client;
    assert(!client.can_toggle_parking(false, false, false));
    client.engine_availability(true);
    assert(!client.can_toggle_parking(false, false, false)); // no hold field yet
    client.reverse_event(true);
    assert(client.direction == mm_ui::Direction::Reverse);
    const auto now = std::chrono::steady_clock::now();
    client.mode_event(EngineMode::Fast, now);
    assert(client.direction == mm_ui::Direction::Fast);
    client.reverse_event(false);  // old field must not erase Fast
    assert(client.direction == mm_ui::Direction::Fast);
    assert(client.fast_or_last_known_fast());
    client.refresh_engine_mode(now + 3s);
    assert(client.direction == mm_ui::Direction::Fast);
    client.refresh_engine_mode(now + 5s);
    assert(client.direction == mm_ui::Direction::Fast);
    assert(client.mode_stale);
    assert(client.fast_or_last_known_fast()); // stale Fast must not re-enable video
    client.mode_event(EngineMode::Slow, now + 6s);
    assert(client.direction == mm_ui::Direction::Slow);
    assert(!client.mode_stale);
    client.parking_hold_event(true);
    assert(client.parking_hold_seen && client.parking_hold_enabled);
    assert(client.parking_label(false)=="S:STOP REQ");
    assert(client.parking_label(true)=="S:WAIT");
    assert(client.can_toggle_parking(false, false, false)); // basic radio
    assert(client.can_toggle_parking(true, false, false));  // monitor
    assert(client.can_toggle_parking(true, true, false));   // monitor overlay
    assert(client.can_toggle_parking(false, true, false)); // video only
    assert(!client.can_toggle_parking(false, false, true)); // request in flight
    client.mode_event(EngineMode::Parking, now + 7s);
    assert(client.direction == mm_ui::Direction::Parking);
    assert(!client.fast_or_last_known_fast());
    client.parking_hold_event(false);
    assert(!client.parking_hold_enabled);
    assert(client.parking_label(false)=="S:DEPART");
    assert(client.can_toggle_parking(false, false, false)); // enable hold again
    assert(!client.fast_or_last_known_fast());
    client.mode_event(EngineMode::Reverse, now + 7s);
    assert(client.direction == mm_ui::Direction::Reverse);
    assert(client.parking_label(false)=="S:CONTINUE");
    assert(client.parking_label(false,true)=="S:---");
    client.engine_availability(false);
    assert(client.direction == mm_ui::Direction::Unknown);
    assert(!client.parking_hold_seen);
    assert(client.parking_label(false)=="S:--");
    assert(!client.can_toggle_parking(false, false, false));

    std::cout << "60-second parking cycle, hold/release, CPU load, UI and volume passed\n";
}
