#include "controller-dirty-state.hpp"
#include "mm-client-state.hpp"
#include <cassert>
#include <iostream>

int main() {
    using namespace controller;
    using controller_ui::DirtyState;
    DirtyState changes;
    auto now=DirtyState::Clock::now();
    Snapshot state;
    auto &n=state.nodes[1];
    n.values[index(Knob::DemoCpu)]=50; n.statuses[index(Knob::DemoCpu)]=Status::Ok;
    auto cmd=Command{123,Target::Engine,Knob::DemoCpu,90,Status::Pending};
    assert(!changes.dirty());
    assert(changes.begin(cmd,state,now) && changes.pending() && !changes.dirty());
    assert(!changes.begin(cmd,state,now));
    auto ack=cmd; ack.status=Status::Pending; assert(!changes.observe(ack));
    ack.status=Status::Denied; assert(changes.observe(ack) && !changes.dirty());
    ++cmd.serial; assert(changes.begin(cmd,state,now));
    ack=cmd; ack.status=Status::Ok; ++ack.serial; assert(!changes.observe(ack));
    ack=cmd; ack.status=Status::Ok; ack.knob=Knob::DemoRam; assert(!changes.observe(ack));
    ack=cmd; ack.status=Status::Ok; assert(changes.observe(ack) && changes.dirty());
    assert(!changes.observe(ack)); // unrelated/repeated status is not a new edit
    n.values[index(Knob::DemoCpu)]=90;
    ++cmd.serial; cmd.value=50; assert(changes.begin(cmd,state,now));
    ack=cmd; ack.status=Status::Ok; assert(changes.observe(ack) && !changes.dirty());
    n.values[index(Knob::DemoCpu)]=50;
    ++cmd.serial; cmd.value=50; assert(changes.begin(cmd,state,now));
    ack=cmd; ack.status=Status::Ok; assert(changes.observe(ack) && !changes.dirty());
    ++cmd.serial; cmd.value=75; assert(changes.begin(cmd,state,now));
    assert(changes.expire(now+std::chrono::seconds(21)) && !changes.dirty());
    ++cmd.serial; assert(changes.begin(cmd,state,now));
    ack=cmd; ack.status=Status::Ok; assert(changes.observe(ack) && changes.dirty());
    changes.persisted(); assert(!changes.dirty());
    n.statuses[index(Knob::DemoCpu)]=Status::Unknown;
    assert(!changes.begin(cmd,state,now));
    // CPUWeight's equivalent representation isn't a change.
    n.statuses[index(Knob::CpuWeight)]=Status::Ok;
    n.values[index(Knob::CpuWeight)]=0xfffffffeu;
    cmd={456,Target::Engine,Knob::CpuWeight,100,Status::Pending};
    assert(changes.begin(cmd,state,now)); ack=cmd; ack.status=Status::Ok;
    assert(changes.observe(ack) && !changes.dirty());

    // Only a confirmed manual switch changes the session dirty state.
    state.auto_enabled=0;
    cmd={500,Target::Controller,Knob::AutoLoad,1,Status::Pending};
    assert(changes.begin(cmd,state,now) && !changes.dirty());
    ack=cmd; ack.status=Status::Failed; assert(changes.observe(ack) && !changes.dirty());
    ++cmd.serial; assert(changes.begin(cmd,state,now));
    ack=cmd; ack.status=Status::Ok; assert(changes.observe(ack) && changes.dirty());
    state.auto_enabled=1; ++cmd.serial; cmd.value=0;
    assert(changes.begin(cmd,state,now)); ack=cmd; ack.status=Status::Ok;
    assert(changes.observe(ack) && !changes.dirty());
    state.auto_enabled=0xffffffffu; assert(!changes.begin(cmd,state,now));
    state.auto_enabled=0; cmd.value=1; ++cmd.serial;
    assert(changes.begin(cmd,state,now)); ack=cmd; ack.status=Status::Ok;
    assert(changes.observe(ack) && changes.dirty()); changes.persisted(); assert(!changes.dirty());

    // Shared lock changes have their own dirty-state entry; AutoLoad is independent.
    n.values[index(Knob::SharedMutex)]=0;n.statuses[index(Knob::SharedMutex)]=Status::Ok;
    cmd={600,Target::Engine,Knob::SharedMutex,1,Status::Pending};
    assert(changes.begin(cmd,state,now));ack=cmd;ack.status=Status::Unavailable;
    assert(changes.observe(ack)&&!changes.dirty());
    ++cmd.serial;assert(changes.begin(cmd,state,now));ack=cmd;ack.status=Status::Ok;
    assert(changes.observe(ack)&&changes.dirty());
    n.values[index(Knob::SharedMutex)]=1;cmd.value=0;++cmd.serial;
    assert(changes.begin(cmd,state,now));ack=cmd;ack.status=Status::Ok;
    assert(changes.observe(ack)&&!changes.dirty());

    mm_ui::ClientState ui;
    ui.radio_availability(true); ui.engine_availability(true); ui.sensor_availability(true);
    demo_health::Message h; h.cpu_metrics_valid=true; h.sequence=10; h.cpu_deadline_misses=29;
    ui.radio_health_event(h); h.cpu_deadline_misses=10; ui.engine_health_event(h);
    h.cpu_deadline_misses=3; ui.sensors_health_event(h);
    assert(ui.radio.overruns.value()==29 && ui.engine.overruns.value()==10 && ui.sensors.overruns.value()==3);
    assert(ui.reset_monitor_overruns(DirtyState::Clock::now())==3);
    assert(ui.radio.overruns.value()==0 && ui.engine.overruns.value()==0 && ui.sensors.overruns.value()==0);
    assert(ui.radio.cpu_metrics.deadline_misses==29); // wire telemetry unaffected
    h.sequence=11; h.cpu_deadline_misses=34; ui.radio_health_event(h); assert(ui.radio.overruns.value()==5);
    ui.radio_availability(false); ui.radio_availability(true);
    h.sequence=12; h.cpu_deadline_misses=36; ui.radio_health_event(h); assert(ui.radio.overruns.value()==7);
    h.sequence=1; h.cpu_deadline_misses=2; ui.radio_health_event(h); assert(ui.radio.overruns.value()==2);
    ui.engine_health_at-=std::chrono::seconds(5);
    ui.sensor_availability(false);
    assert(ui.reset_monitor_overruns(DirtyState::Clock::now())==1);
    assert(ui.radio.overruns.value()==0);
    ui.emergency_reset_overruns(); // also reset known stale/offline source baselines
    assert(ui.radio.overruns.value()==0&&ui.engine.overruns.value()==0&&ui.sensors.overruns.value()==0);
    ui.sensor_availability(true); h.sequence=11;h.cpu_deadline_misses=5;ui.sensors_health_event(h);
    assert(ui.sensors.overruns.value()==2);
    assert(ui.engine.cpu_metrics.deadline_misses==10);
    std::cout << "Controller session and measurement reset tests passed\n";
}
