#include "vehicle-dynamics.hpp"
#include "drive-state-machine.hpp"
#include "mm-client-state.hpp"
#include <cassert>
#include <iostream>
using namespace std::chrono_literals;
using namespace drive;

// Closed-loop pure model; no sleep, real hardware or middleware needed.
int main() {
    const Lease::Time t{};
    Vehicle vehicle(t);
    Guardian guardian;
    std::uint32_t seq=0, serial=0;
    auto sample=[&](Lease::Time now){ vehicle.advance(now); auto m=vehicle.motion(++seq);
        assert(guardian.observe(m,now)); assert(guardian.observe_range({m.sequence,m.position_mm,100000},now)); return m; };
    auto request=[&](Mode mode,Lease::Time now,std::uint32_t flags=0){
        return guardian.request({++serial,mode,Status::Pending,flags},now); };
    auto apply=[&](Lease::Time now){ auto a=guardian.tick(now);
        assert(vehicle.apply(a.mode,a.emergency?kEmergency:0,now,a.reverse_limit_mm_s)==Status::Ok); return a; };
    assert(request(Mode::Slow,t)==Status::Unavailable);
    sample(t); assert(!guardian.fresh(t)); sample(t+200ms);
    assert(request(Mode::Fast,t+200ms)==Status::Invalid);
    assert(request(Mode::Reverse,t+200ms,kRenew)==Status::Denied);
    assert(request(Mode::Reverse,t+200ms)==Status::Ok);
    assert(apply(t+200ms).mode==Mode::Reverse);
    auto now=t+200ms;
    auto step=[&](Mode renew,unsigned ticks){
        for(unsigned i=0;i<ticks;++i){ now+=200ms; sample(now);
            if(i%5==0) assert(request(renew,now,kRenew)==Status::Ok);
            apply(now);
        }
    };
    step(Mode::Reverse,15);
    assert(vehicle.motion(1).kmh()==-10);
    assert(request(Mode::Fast,now)==Status::Invalid);
    assert(request(Mode::Slow,now)==Status::Ok);
    assert(apply(now).mode==Mode::Halt);
    assert(vehicle.speed()<0 && vehicle.reversing());
    // Opposite direction cannot be commanded locally while still moving.
    assert(vehicle.apply(Mode::Slow,0,now)==Status::Denied);
    bool crossed=false;
    for(int i=0;i<30;++i){
        now+=200ms; auto m=sample(now);
        if(i%5==0) assert(request(Mode::Slow,now,kRenew)==Status::Ok);
        auto action=guardian.tick(now);
        if(action.mode==Mode::Slow && !crossed){assert(m.stopped);crossed=true;}
        if(m.speed_mm_s<0) assert(action.mode==Mode::Halt && m.reversing());
        apply(now);
    }
    assert(crossed && vehicle.motion(1).kmh()==20);
    assert(request(Mode::Fast,now)==Status::Ok); apply(now);
    step(Mode::Fast,40); assert(vehicle.motion(1).kmh()==50);
    assert(request(Mode::Reverse,now)==Status::Invalid);
    assert(request(Mode::Slow,now)==Status::Ok); apply(now);
    step(Mode::Slow,25); assert(vehicle.motion(1).kmh()==20);
    assert(request(Mode::Parking,now)==Status::Ok); assert(apply(now).mode==Mode::Halt);
    for(int i=0;i<20;++i){now+=200ms;sample(now);apply(now);}
    assert(vehicle.stopped() && vehicle.mode()==Mode::Parking);
    assert(request(Mode::Slow,now)==Status::Ok); apply(now); step(Mode::Slow,25);
    assert(request(Mode::Fast,now)==Status::Ok);apply(now);step(Mode::Fast,40);
    // Simulated OOM/client loss: guardian must not keep refreshing motion.
    for(int i=0;i<30;++i){now+=200ms; sample(now);apply(now);}
    assert(vehicle.mode()==Mode::Parking && vehicle.stopped() && guardian.fault());
    assert(request(Mode::Fast,now,kRenew)==Status::Denied);
    assert(request(Mode::Slow,now)==Status::Ok); apply(now); step(Mode::Slow,25);
    // No fresh Engine motion, including duplicate replay.
    auto m=sample(now); assert(!guardian.observe(m,now+2s));
    assert(guardian.tick(now+2s).emergency);
    assert(request(Mode::Slow,now+2s,kRenew)==Status::Unavailable);
    // Controller/routing lost: Engine must brake autonomously, and a late
    // renewal cannot clear the emergency latch.
    Vehicle isolated(t);
    assert(isolated.apply(Mode::Slow,0,t)==Status::Ok);
    isolated.advance(t+4s); assert(isolated.speed()>0);
    isolated.advance(t+5100ms); assert(isolated.emergency() && isolated.mode()==Mode::Halt);
    assert(isolated.apply(Mode::Slow,kRenew,t+5200ms)==Status::Denied);
    isolated.advance(t+20s); assert(isolated.stopped()&&isolated.mode()==Mode::Parking);
    assert(isolated.apply(Mode::Slow,0,t+20s)==Status::Denied);
    assert(isolated.apply(Mode::Parking,0,t+20s)==Status::Ok);
    assert(isolated.apply(Mode::Reverse,0,t+20s)==Status::Ok);
    isolated.advance(t+21s); assert(isolated.speed()<0);
    assert(isolated.apply(Mode::Parking,kEmergency,t+21s)==Status::Ok);
    assert(isolated.mode()==Mode::Halt && isolated.reversing());
    isolated.advance(t+22s); assert(isolated.stopped()&& !isolated.reversing());
    // Emergency must supersede a motion request even when the most recent
    // feedback still says Park (an authorized command may be in flight).
    Guardian racing;
    racing.observe({1,Mode::Parking,0,true,false},t);
    racing.observe({2,Mode::Parking,0,true,false},t+200ms);
    assert(racing.request({1,Mode::Slow,Status::Pending,0},t+200ms)==Status::Ok);
    assert(racing.tick(t+200ms).mode==Mode::Slow);
    assert(racing.request({2,Mode::Parking,Status::Pending,kEmergency},t+250ms)==Status::Ok);
    assert(racing.tick(t+250ms).emergency);
    assert(racing.request({3,Mode::Reverse,Status::Pending,0},t+260ms)==Status::Denied);
    racing.observe({3,Mode::Parking,0,true,true},t+400ms);
    assert(!racing.tick(t+400ms).emergency);
    racing.observe({4,Mode::Parking,0,true,false},t+600ms);
    racing.observe_range({4,0,6000},t+600ms);
    assert(racing.request({4,Mode::Reverse,Status::Pending,0},t+600ms)==Status::Ok);
    Vehicle stale_renewal(t);
    assert(stale_renewal.apply(Mode::Slow,0,t)==Status::Ok);
    assert(stale_renewal.apply(Mode::Halt,0,t+1s)==Status::Ok);
    assert(stale_renewal.apply(Mode::Slow,kRenew,t+1100ms)==Status::Denied);
    // Signed atomic telemetry + strict validation and UI stale behavior.
    Motion source{42,Mode::Halt,-1234,false,true,-4567,8901}, decoded;
    auto bytes=encode_motion(source);
    assert(decode_motion(bytes.data(),bytes.size(),decoded)&&decoded.speed_mm_s==-1234 && decoded.emergency && decoded.position_mm==-4567 && decoded.parking_origin_mm==8901);
    assert(!decode_motion(bytes.data(),19,decoded));
    auto bad=bytes;bad[19]=3;assert(!decode_motion(bad.data(),bad.size(),decoded));
    bad=bytes;bad[11]=3;assert(!decode_motion(bad.data(),bad.size(),decoded));
    mm_ui::ClientState ui; ui.engine_availability(true); ui.motion_event(source,t);
    assert(ui.motion_fresh(t) && ui.reversing_now(t) && ui.direction==mm_ui::Direction::Halt);
    ui.motion_event(source,t+800ms); // duplicate must not refresh age
    ui.refresh_engine_mode(t+1100ms);
    assert(ui.mode_stale && !ui.motion_fresh(t+1100ms) && !ui.reversing_now(t+1100ms));
    ui.engine_availability(false); assert(!ui.motion_seen);
    // Emergency supersedes an in-flight drive request and correlates flags.
    Session session(0); Command outgoing;
    session.select(Mode::Slow);assert(session.tick(t,true,outgoing));auto old=outgoing;
    session.select(Mode::Parking,true);assert(session.tick(t+10ms,true,outgoing));
    assert(outgoing.flags==kEmergency && outgoing.serial!=old.serial);
    old.status=Status::Ok;assert(!session.observe(old));
    auto wrong=outgoing;wrong.flags=0;wrong.status=Status::Ok;assert(!session.observe(wrong));
    outgoing.status=Status::Ok;assert(session.observe(outgoing));
    // Automatic phase deadlines pause while a transition is being mediated.
    Journey journey; assert(journey.start(t));assert(!journey.advance(t+5s,false));
    assert(!journey.advance(t+14s,true));assert(journey.advance(t+15s,true));
    assert(journey.mode()==Mode::Slow);
    std::cout << "Vehicle physics, guarded transitions, watchdogs, telemetry and session passed\n";
}
