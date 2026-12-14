#include "presentation-evidence.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace std::chrono_literals;
using presentation::Measurements;
using K=controller::Knob;
controller::Snapshot setup() {
    controller::Snapshot s; s.sequence=1;
    for(unsigned j=0;j<3;++j) {
        auto &n=s.nodes[j]; n.available=1;n.health=1;n.age_ms=0;
        n.values.fill(0);n.statuses.fill(controller::Status::Ok);
        n.cpu.window_valid=1;n.cpu.active=1;n.cpu.share=j*2500;
        n.cpu.work_total=10;n.cpu.cycle_total=5;n.cpu.skipped_total=1;
        n.values[controller::index(K::Affinity)]=j?2:0;
    }
    return s;
}
int main() {
    auto t=presentation::Time{};auto s=setup();Measurements m;
    auto cfg=setup();
    cfg.nodes[1].values[controller::index(K::DemoCpu)]=80;
    cfg.nodes[2].values[controller::index(K::DemoCpu)]=50;
    for(auto j:{1,2}) cfg.nodes[j].cpu.period_ms=100;
    assert(Measurements::experiment(0,cfg));assert(!Measurements::experiment(1,cfg));
    cfg.nodes[0].values[controller::index(K::CpuWeight)]=31;
    assert(Measurements::experiment(1,cfg));assert(!Measurements::experiment(2,cfg));
    cfg.nodes[2].values[controller::index(K::Affinity)]=1;
    assert(Measurements::experiment(2,cfg));
    cfg.nodes[2].values[controller::index(K::SharedMutex)]=1;
    assert(!Measurements::experiment(2,cfg));
    assert(m.start(0,t,s));
    for(unsigned i=1;i<=30;++i) {
        ++s.sequence;
        for(unsigned j:{1u,2u}) {s.nodes[j].cpu.work_total+=2;s.nodes[j].cpu.cycle_total+=1;}
        auto expected=i==30?Measurements::Tick::Complete:Measurements::Tick::Running;
        assert(m.tick(t+std::chrono::seconds(i),s,true)==expected);
    }
    const auto &r=m.results()[0];assert(r.valid&&r.seconds==30&&r.work[0]==60&&r.cycle[1]==30);
    assert(r.cpu[0]==25&&r.cpu[1]==50&&r.qm_weight==0&&r.engine_mask==2);
    assert(m.start(1,t+31s,s));++s.sequence;s.nodes[0].values[controller::index(K::CpuWeight)]=31;
    assert(m.tick(t+32s,s,true)==Measurements::Tick::Invalid&&!m.complete(1)&&m.complete(0));
    assert(m.start(1,t+33s,s));++s.sequence;s.nodes[1].cpu.work_total=0;
    assert(m.tick(t+34s,s,true)==Measurements::Tick::Invalid);
    assert(m.start(1,t+35s,s));assert(m.tick(t+36s,s,false)==Measurements::Tick::Invalid);
    assert(m.start(1,t+37s,s));assert(m.tick(t+70s,s,true)==Measurements::Tick::Invalid);
    assert(m.start(1,t+75s,s,{{100,100}}));++s.sequence;
    assert(m.tick(t+76s,s,true,{{1,101}})==Measurements::Tick::Invalid);
    s.nodes[2].age_ms=5000;assert(!m.start(2,t,s));
    m.clear();assert(!m.complete(0));
    std::cout<<"Presentation measurement deltas, fixed window and invalidation passed\n";
}
