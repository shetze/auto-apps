#ifdef NDEBUG
#undef NDEBUG // Keep checks active in RPM Release builds.
#endif
#include "controller-measurements.hpp"
#include "measurement-client.hpp"
#include <cassert>
#include <iostream>
using namespace std::chrono_literals;
using namespace measurement;
struct Fixture {
    Store store; controller::Snapshot s; Health h{}; Times times{}; Time t=Time{}+100s;
    Fixture(){s.sequence=1;for(unsigned i=0;i<4;++i){auto &n=s.nodes[i];n.available=1;n.health=1;n.age_ms=0;n.values.fill(0);n.statuses.fill(controller::Status::Ok);n.parent_mask=3;n.values[controller::index(controller::Knob::Affinity)]=2;
      auto &d=h[i];d.cpu=d.ram=demo_health::Level::Normal;d.cpu_metrics_valid=d.ram_metrics_valid=true;d.sequence=100;d.cpu_share_centi_percent=i*2500;d.cpu_deadline_misses=10;d.cycle_misses_total=5;d.window_valid=i==1||i==2;d.window_sequence=1;d.cpu_period_ms=d.cycle_deadline_ms=100;d.cpu_active=d.window_valid;d.shared_mutex.valid=d.window_valid;times[i]=t;}}
    Reply request(Request r,bool write=true,bool ready=true){return store.request(r,t,s,h,times,ready,write);}
    Request start(unsigned cell=0){return {1,Operation::Start,30000,"Experiment",{{cell,0}}};}
    void advance(bool tick=true){t+=1s;for(unsigned i=1;i<4;++i){++h[i].sequence;++h[i].window_sequence;h[i].cpu_deadline_misses+=2;h[i].cycle_misses_total++;h[i].shared_mutex.contentions++;times[i]=t;}if(tick)store.tick(t,s,h,times,true);}
};
int main(){
    Fixture f;auto &m=f.store;
    assert(f.request(f.start(),false).error==Error::Denied);
    assert(f.request(f.start(),true,false).error==Error::Unavailable);
    auto q=f.start();auto qbytes=encode(q);Request q2;assert(decode(qbytes.data(),qbytes.size(),q2)&&q2.cells[0].cell==0&&q2.duration_ms==30000);qbytes.push_back(0);assert(!decode(qbytes.data(),qbytes.size(),q2));
    auto r=f.request(q);assert(r.error==Error::None&&r.records[0].state==State::Recording);auto id=r.records[0].generation;
    assert(f.request(f.start(1)).error==Error::Busy);
    for(int i=0;i<30;++i)f.advance();
    assert(!m.active());auto &c=m.cell(0);assert(c.state==State::Valid&&c.elapsed_ms==30000&&c.metrics[1].work==60&&c.metrics[2].cycle==30&&c.metrics[1].cpu_mean==2500&&c.metrics[1].mutex_contentions==30&&c.metrics[0].cpu_mean==kMissing);
    r=f.request({2,Operation::Get,0,"",{{0,id},{9,0}}},false);assert(r.records.size()==2&&r.records[1].state==State::Empty);
    auto bytes=encode(r);Reply rr;assert(decode(bytes.data(),bytes.size(),rr)&&rr.records[0].metrics[1].work==60&&rr.records[0].generation==id);assert(!decode(bytes.data(),bytes.size()-1,rr));
    assert(f.request({3,Operation::Get,0,"",{{0,id+1}}},false).error==Error::Generation);
    assert(f.request(f.start(1)).error==Error::None);f.s.nodes[0].values[1]=31;f.advance();assert(m.cell(1).state==State::Invalid&&m.cell(1).reason==Reason::Configuration&&m.cell(0).state==State::Valid);
    assert(f.request(f.start(1)).error==Error::None);f.advance(false);f.h[1].cpu_deadline_misses=0;m.tick(f.t,f.s,f.h,f.times,true);assert(m.cell(1).reason==Reason::Counter);
    assert(f.request(f.start(1)).error==Error::None);m.tick(f.t+5s,f.s,f.h,f.times,true);assert(m.cell(1).state==State::Invalid);
    f.advance();assert(f.request(f.start(1)).error==Error::None);auto id1=m.cell(1).generation;
    assert(f.request({3,Operation::Clear,0,"",{{1,id1}}}).error==Error::Busy);assert(f.request({4,Operation::Abort,0,"",{{1,id1}}}).records[0].state==State::Aborted);assert(f.request({5,Operation::Clear,0,"",{{1,id1}}}).records[0].state==State::Empty);
    Inbox inbox;Request sent;Client client(inbox,[&](const Request &req){sent=req;});std::vector<Ref> refs{{0,0}};assert(client.bind(refs)&&refs[0].generation==0);
    assert(client.start(2,2000,"Two",f.t));refs={{2,0}};assert(!client.bind(refs));
    auto reply=f.request(sent);inbox.receive(reply);assert(client.poll(f.t,true)==Client::Tick::Running);
    f.advance();assert(client.poll(f.t,true)==Client::Tick::Running);inbox.receive(f.request(sent));f.advance();assert(client.poll(f.t,true)==Client::Tick::Running);inbox.receive(f.request(sent));assert(client.poll(f.t,true)==Client::Tick::Complete);assert(client.bind(refs)&&refs[0].generation==m.cell(2).generation);
    std::cout<<"Controller measurement store: bounds, deltas, lifecycle, generation and client orchestration passed\n";
}
