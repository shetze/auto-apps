#include "vehicle-dynamics.hpp"
#include "drive-state-machine.hpp"
#include "sensors-activation.hpp"
#include "sensors-simulation.hpp"
#include <cassert>
#include <iostream>
#include <deque>
using namespace std::chrono_literals;
using namespace drive;
using namespace parking;

// Exercise the real pure components at the production periods, with delayed
// range delivery and actuator commands. No wall-clock sleeps or middleware.
class Harness {
public:
    explicit Harness(int sensor_delay_ms=100,int command_delay_ms=50)
        :vehicle(now),sensor_delay(sensor_delay_ms),command_delay(command_delay_ms) {
        camera.engine_availability(true); run(600);
    }
    Lease::Time now{};
    Vehicle vehicle;
    Guardian guardian;
    sensors::Activation camera;
    Mode intent=Mode::Parking;
    std::uint32_t seq=0,serial=0;
    int elapsed=0, sensor_delay, command_delay;
    int min_clearance=6000, first_stop=-1;
    bool range_online=true,controller_online=true,renew=true,limited=false;
    Status request(Mode mode,std::uint32_t flags=0) {
        auto status=guardian.request({++serial,mode,Status::Pending,flags},now);
        if(status==Status::Ok) intent=mode;
        return status;
    }
    void run(int ms) {
        for(int i=0;i<ms;i+=10) {
            now+=10ms; elapsed+=10; vehicle.advance(now);
            auto m=vehicle.motion(seq);
            min_clearance=std::min(min_clearance,parking::distance(m));
            if(first_stop<0 && m.mode==Mode::Halt && m.stopped && guardian.parking_state()==State::Blocked) first_stop=elapsed;
            if(elapsed%200==0) {
                m=vehicle.motion(++seq);
                guardian.observe(m,now); camera.engine_motion(m);
                if(range_online) ranges.push_back({elapsed+sensor_delay,parking::sample(m)});
            }
            while(!ranges.empty() && ranges.front().due<=elapsed) {
                guardian.observe_range(ranges.front().r,now); ranges.pop_front();
            }
            if(controller_online && renew && elapsed%1000==0 && intent!=Mode::Parking && !guardian.fault())
                assert(request(intent,kRenew)==Status::Ok);
            if(controller_online && elapsed%50==0) {
                auto a=guardian.tick(now);
                if(a.mode==Mode::Reverse && a.reverse_limit_mm_s<kMaxReverseMmS) limited=true;
                const bool changed=!sent || last.mode!=a.mode || last.emergency!=a.emergency || last.reverse_limit_mm_s!=a.reverse_limit_mm_s;
                if(changed || (a.mode!=Mode::Parking && elapsed-last_sent >= (a.mode==Mode::Reverse?150:500))) {
                    const auto flags=a.emergency?kEmergency:sent&&last.mode==a.mode&&!last.emergency&&a.mode!=Mode::Parking?kRenew:0u;
                    commands.push_back({elapsed+command_delay,a,flags}); last=a; last_sent=elapsed; sent=true;
                }
            }
            while(!commands.empty() && commands.front().due<=elapsed) {
                const auto c=commands.front();commands.pop_front();
                const auto result=vehicle.apply(c.a.mode,c.flags,now,c.a.reverse_limit_mm_s);
                // A late renewal can be rejected after the local watchdog.
                if(result!=Status::Ok) { guardian.trip(); }
            }
        }
    }
private:
    struct DelayedRange {int due; Range r;};
    struct DelayedAction {int due; Guardian::Action a;std::uint32_t flags;};
    std::deque<DelayedRange> ranges;
    std::deque<DelayedAction> commands;
    Guardian::Action last;
    bool sent=false; int last_sent=0;
};

int main() {
    // Normal approach with different nominal transport delays.
    for(int sensor_delay:{0,100,200,300}) for(int cmd_delay:{0,50,100}) {
        Harness h(sensor_delay,cmd_delay);
        const int started=h.elapsed;
        assert(h.request(Mode::Reverse)==Status::Ok);
        h.run(15000);
        const auto m=h.vehicle.motion(1);
        const auto clearance=parking::distance(m);
        std::cout << "Approach delays " << sensor_delay << '/' << cmd_delay << " ms: " << clearance << " mm in " << h.first_stop-started << " ms\n";
        assert(h.first_stop>=started && h.first_stop-started<10000);
        assert(h.limited && h.guardian.parking_state()==State::Blocked);
        assert(h.vehicle.mode()==Mode::Halt && h.vehicle.stopped());
        assert(clearance>=kMinMm && clearance<=kStopMm);
        assert(h.min_clearance>=kMinMm && h.camera.active());
        // Repeated fresh and renewal Reverse cannot make the vehicle creep.
        assert(h.request(Mode::Reverse)==Status::Denied);
        const auto position=h.vehicle.position(); h.run(3000);
        assert(h.vehicle.position()==position);
        assert(h.request(Mode::Halt)==Status::Ok);h.run(300);
        assert(h.request(Mode::Reverse)==Status::Denied);
        assert(h.request(Mode::Slow)==Status::Ok);
        h.run(1000); assert(h.vehicle.speed()>0 && h.camera.active());
        assert(h.guardian.parking_state()==State::Blocked); // not yet at release distance
        h.run(2500); assert(!h.camera.active() && h.guardian.parking_state()==State::Inactive);
        assert(h.request(Mode::Parking)==Status::Ok);h.run(5000);
        auto park=h.vehicle.motion(1); assert(park.stopped && park.mode==Mode::Parking);
        assert(park.parking_origin_mm==park.position_mm && parking::distance(park)==6000);
        assert(h.request(Mode::Reverse)==Status::Ok);h.run(15000);
        assert(h.vehicle.stopped() && h.guardian.parking_state()==State::Blocked);
    }
    // Sensor failure, or routing/controller loss at different points of the
    // approach, must cause a stop with the model's clearance preserved.
    for(int lost_at=500;lost_at<=7500;lost_at+=500) {
        for(bool controller_lost:{false,true}) {
            Harness h(100,50);assert(h.request(Mode::Reverse)==Status::Ok);h.run(lost_at);
            if(controller_lost) h.controller_online=false;
            else {h.range_online=false;h.guardian.sensor_lost();}
            h.run(5000);
            assert(h.vehicle.stopped());
            assert(h.min_clearance>=kMinMm);
            if(!controller_lost) assert(h.guardian.request({99,Mode::Reverse,Status::Pending,0},h.now)!=Status::Ok);
        }
    }
    // Range must match a recent Engine heartbeat; ahead-of-motion arrivals
    // must not destroy the valid preceding observation. Duplicate cannot renew.
    Assistant a; Lease::Time t{};
    Motion m{1,Mode::Parking,0,true,false,0,0};
    a.motion(m,t);assert(a.observe(parking::sample(m),t)); assert(a.fresh(t));
    auto later=m; later.sequence=2;later.position_mm=-100;
    assert(a.observe(parking::sample(later),t+200ms));assert(a.fresh(t+200ms));
    a.motion(later,t+210ms);assert(a.clearance(later,t+210ms)==5900);
    assert(!a.observe(parking::sample(later),t+500ms));assert(!a.fresh(t+900ms));
    auto new_scene=later;new_scene.sequence=3;new_scene.position_mm=10000;new_scene.parking_origin_mm=10000;
    a.motion(new_scene,t+300ms);assert(!a.fresh(t+300ms));
    assert(a.observe(parking::sample(new_scene),t+300ms));assert(a.clearance(new_scene,t+300ms)==6000);
    Guardian no_sensor;no_sensor.observe(m,t);m.sequence=2;no_sensor.observe(m,t+200ms);
    assert(no_sensor.request({1,Mode::Reverse,Status::Pending,0},t+200ms)==Status::Unavailable);
    assert(no_sensor.request({2,Mode::Reverse,Status::Pending,0,1000},t+200ms)==Status::Invalid);
    // Camera standstill and forward hysteresis, front view and cm conversion.
    sensors::Activation cam;cam.engine_availability(true);
    Motion near{3,Mode::Reverse,-500,false,false,-5400,0};cam.engine_motion(near);assert(cam.active());
    near.mode=Mode::Halt;near.speed_mm_s=0;near.stopped=true;cam.engine_motion(near);assert(cam.active());
    auto frame=sensors::simulate_camera({},600,cam.epoch(),1);
    auto frame2=sensors::simulate_camera({},600,cam.epoch(),2);
    assert(frame.cells.size()==frame2.cells.size());
    int lamps=0;for(size_t i=0;i<frame.cells.size();++i) {
        assert(frame.cells[i].glyph==frame2.cells[i].glyph && frame.cells[i].colors==frame2.cells[i].colors);
        lamps+=frame.cells[i].glyph=='O' && frame.cells[i].colors==0x8f;
    } assert(lamps>0);
    auto close=sensors::simulate_ultrasonic(600,1,1),far=sensors::simulate_ultrasonic(5000,1,2);
    assert(close.millimeters[1]==600 && far.millimeters[1]==5000);
    near.mode=Mode::Slow;near.stopped=false;near.speed_mm_s=1000;near.position_mm=-1100;cam.engine_motion(near);assert(cam.active());
    near.position_mm=-1000;cam.engine_motion(near);assert(!cam.active());
    cam.stale();assert(cam.state()==sensors::CameraState::Fault);
    // Protocol round trips including signed penetration and wrong lengths.
    Range rr{44,-6100,-100},decoded;auto data=parking::encode(rr);
    assert(parking::decode(data.data(),data.size(),decoded)&&decoded.distance_mm==-100 && decoded.position_mm==-6100);
    assert(!parking::decode(data.data(),data.size()-1,decoded));
    Report report{8,State::Blocked},report2;data=parking::encode(report);
    assert(parking::decode(data.data(),data.size(),report2)&&report2.state==State::Blocked);
    data[11]=9;assert(!parking::decode(data.data(),data.size(),report2));
    Journey journey;assert(journey.start(t));assert(journey.finish_reverse(t+7s));assert(journey.mode()==Mode::Slow);
    assert(!journey.finish_reverse(t+8s));
    std::cout << "Parking assistant: approach, latched stop, departure, repeat, freshness, loss and camera passed\n";
}
