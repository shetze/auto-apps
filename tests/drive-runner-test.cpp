#include "drive-protocol.hpp"
#include "demo-runner.hpp"
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace std::chrono_literals;
using drive::Mode;
using drive::Status;

int main(int argc,char **argv) {
    assert(argc==3);
    using Time=drive::Lease::Time;
    const Time t{};
    drive::Command cmd{42,Mode::Fast,Status::Pending},decoded;
    auto bytes=drive::encode(cmd);
    assert(bytes.size()==16 && drive::decode(bytes.data(),bytes.size(),decoded));
    assert(decoded.serial==42 && decoded.mode==Mode::Fast && decoded.status==Status::Pending);
    for (auto size:{0u,15u,17u}) assert(!drive::decode(bytes.data(),size,decoded));
    auto invalid=bytes;invalid[11]=5;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    invalid=bytes;invalid[15]=9;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    invalid=bytes;invalid[7]=0;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    invalid=bytes;invalid[0]=0;assert(!drive::decode(invalid.data(),invalid.size(),decoded));

    drive::Lease lease;
    assert(lease.mode()==Mode::Parking && !lease.expire(t+100s));
    assert(lease.apply(Mode::Reverse,t));
    assert(!lease.apply(Mode::Reverse,t+1s)); // same command renews without transition
    assert(!lease.expire(t+5999ms));
    assert(lease.expire(t+6s) && lease.mode()==Mode::Parking);
    assert(!lease.expire(t+100s));
    assert(lease.apply(Mode::Fast,t+101s));
    assert(lease.apply(Mode::Halt,t+102s));
    assert(lease.apply(Mode::Parking,t+103s));
    assert(!lease.expire(t+200s));

    drive::Journey journey;
    assert(!journey.automatic()&&journey.mode()==Mode::Parking);
    journey.toggle(t);assert(journey.automatic()&&journey.mode()==Mode::Reverse);
    assert(!journey.advance(t+9s));assert(journey.advance(t+10s)&&journey.mode()==Mode::Slow);
    assert(journey.advance(t+25s)&&journey.mode()==Mode::Fast);
    journey.toggle(t+28s);assert(journey.stopping());
    assert(journey.advance(t+55s)&&journey.mode()==Mode::Parking&&!journey.automatic());
    journey.toggle(t+60s);assert(journey.mode()==Mode::Reverse);
    journey.manual(Mode::Halt);assert(!journey.automatic()&&journey.mode()==Mode::Halt);
    assert(!journey.advance(t+500s));journey.toggle(t+500s);assert(journey.mode()==Mode::Parking);
    journey.toggle(t+600s);assert(journey.advance(t+660s)&&journey.mode()==Mode::Slow);
    journey.manual(Mode::Fast);assert(journey.mode()==Mode::Fast&&!journey.automatic());

    drive::Session session(0xffffffffu);
    drive::Command request;
    assert(!session.tick(t,true,request)); // opening a client sends no motion
    session.select(Mode::Reverse);assert(session.tick(t,true,request));
    assert(request.serial==1 && request.mode==Mode::Reverse && session.pending());
    auto reply=request;reply.serial++;reply.status=Status::Ok;
    assert(!session.observe(reply)); // stale reply
    reply=request;reply.mode=Mode::Slow;reply.status=Status::Ok;assert(!session.observe(reply));
    reply=request;reply.status=Status::Ok;
    assert(session.observe(reply)&&!session.pending());
    assert(!session.tick(t+999ms,true,request));assert(session.tick(t+1s,true,request));
    assert(request.mode==Mode::Reverse&&request.serial==2);
    session.select(Mode::Fast); // do not overlap an outstanding request
    assert(!session.tick(t+1100ms,true,request));
    reply=request;reply.status=Status::Ok;assert(session.observe(reply));
    assert(session.tick(t+1100ms,true,request)&&request.mode==Mode::Fast);
    reply=request;reply.status=Status::Ok;assert(session.observe(reply));
    session.select(Mode::Parking);assert(session.tick(t+1200ms,true,request));
    reply=request;reply.status=Status::Ok;assert(session.observe(reply)&&!session.active());
    assert(!session.tick(t+20s,true,request));
    session.select(Mode::Fast);assert(session.tick(t+21s,true,request));
    assert(session.expired(t+25s));assert(!session.tick(t+25s,true,request));
    assert(!session.active()&&session.error()=="TIMEOUT");
    assert(!session.tick(t+26s,true,request)); // no replay on reconnect
    session.select(Mode::Slow);assert(session.tick(t+27s,true,request));
    reply=request;reply.status=Status::Denied;assert(session.observe(reply));
    assert(!session.active()&&session.error()=="DENIED");
    session.select(Mode::Slow);assert(!session.tick(t+28s,false,request));
    assert(session.error()=="OFFLINE"&&!session.tick(t+29s,true,request));

    using namespace demo_runner;
    Ms time;
    assert(parse_time("0",time)&&time==0ms);assert(parse_time("1.23",time)&&time==1230ms);
    assert(parse_time("86400",time)&&time==86400s);
    for (auto bad:{"-1","1.0001","1.",".5","1e3","86400.001","86401",""}) assert(!parse_time(bad,time));
    assert(valid_name("presentation.md")&&valid_name("hello.demo"));
    for (auto bad:{"../x.demo","/etc/a.demo","defaults","controller-password.hash",".hidden.demo","dir/foo.md"}) assert(!valid_name(bad));
    std::string err,key; std::vector<Step> plain,md,parsed;
    std::ifstream in1(argv[1]),in2(argv[2]);
    assert(parse(in1,false,plain,err)&&parse(in2,true,md,err));
    assert(plain.size()==md.size()&&!plain.empty());
    for (std::size_t i=0;i<plain.size();++i) assert(plain[i].at==md[i].at&&plain[i].key==md[i].key);
    assert(plain.front().key=="0"&&plain.back().key=="0");
    for (auto bad:{"at -1 0","at 1 SHELL","at 1 Q","at 1 F6","at 1 + xyz","at 3 1\nat 2 2","at 1.1234 3"}) {
        std::istringstream in(bad);assert(!parse(in,false,parsed,err));
    }
    std::istringstream incomplete("```auto-apps-demo\nat 1 M\n");assert(!parse(incomplete,true,parsed,err));
    std::istringstream doc("intro\n```sh\nat 0 Q\n```\n```auto-apps-demo\nat 1 SPACE\nat 1.5 ENTER # cue\n```\ntext\n```auto-apps-demo\nat 3 0\n```\n");
    assert(parse(doc,true,parsed,err)&&parsed.size()==3);
    Runner runner(parsed);assert(runner.state()==Runner::State::Ready&&!runner.due(t,key));
    runner.toggle(t);assert(!runner.due(t+999ms,key));assert(runner.due(t+1s,key)&&key=="SPACE");
    runner.pause(t+1200ms);assert(!runner.due(t+99s,key));
    runner.toggle(t+10s);assert(!runner.due(t+10299ms,key));assert(runner.due(t+10300ms,key)&&key=="ENTER");
    assert(!runner.due(t+11799ms,key));assert(runner.due(t+11800ms,key)&&key=="0");
    assert(runner.finish()&&runner.state()==Runner::State::Done);
    runner.toggle(t+20s);assert(!runner.due(t+24s,key)&&runner.state()==Runner::State::Paused);
    runner.toggle(t+30s);assert(runner.due(t+30s,key)&&key=="SPACE");
    runner.abort();assert(!runner.due(t+31s,key));
    std::cout<<"ATD1 protocol, Engine lease, UI journey/session and identical demo timelines passed\n";
}
