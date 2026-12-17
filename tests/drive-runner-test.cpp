#include "drive-protocol.hpp"
#include "demo-runner.hpp"
#include "mm-input-status.hpp"
#include "controller-ui-state.hpp"
#include <stdexcept>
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
    assert(bytes.size()==drive::kBytes && drive::decode(bytes.data(),bytes.size(),decoded));
    assert(decoded.serial==42 && decoded.mode==Mode::Fast && decoded.status==Status::Pending);
    for (auto size:{0u,16u,19u,20u,23u,25u}) assert(!drive::decode(bytes.data(),size,decoded));
    auto invalid=bytes;invalid[11]=5;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    invalid=bytes;invalid[15]=9;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    invalid=bytes;invalid[7]=0;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    invalid=bytes;invalid[0]=0;assert(!drive::decode(invalid.data(),invalid.size(),decoded));

    invalid=bytes;invalid[19]=3;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    invalid=bytes;invalid[19]=drive::kEmergency;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
    cmd={43,Mode::Parking,Status::Pending,drive::kEmergency};bytes=drive::encode(cmd);
    assert(drive::decode(bytes.data(),bytes.size(),decoded)&&decoded.flags==drive::kEmergency);
    invalid=bytes;invalid[19]=drive::kRenew;assert(!drive::decode(invalid.data(),invalid.size(),decoded));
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
    assert(journey.start(t));assert(journey.automatic()&&journey.mode()==Mode::Reverse);
    assert(!journey.advance(t+9s));assert(journey.advance(t+10s)&&journey.mode()==Mode::Slow);
    assert(journey.advance(t+25s)&&journey.mode()==Mode::Fast);
    journey.stop(t+28s);assert(journey.stopping());
    assert(journey.advance(t+55s)&&journey.mode()==Mode::Parking&&!journey.automatic());
    assert(journey.start(t+60s));assert(journey.mode()==Mode::Reverse);
    journey.manual(Mode::Halt);assert(!journey.automatic()&&journey.mode()==Mode::Halt);
    assert(!journey.advance(t+500s));journey.stop(t+500s);assert(journey.mode()==Mode::Parking);
    assert(journey.start(t+600s));assert(journey.advance(t+660s)&&journey.mode()==Mode::Slow);
    journey.manual(Mode::Fast);assert(journey.mode()==Mode::Fast&&!journey.automatic());

    // Signed speed ladder: reversing direction must pass Halt.
    assert(drive::step_mode(Mode::Parking,false)==Mode::Reverse);
    assert(drive::step_mode(Mode::Parking,true)==Mode::Slow);
    auto mode=Mode::Fast;
    for (auto expected:{Mode::Slow,Mode::Halt,Mode::Reverse,Mode::Reverse}) {
        mode=drive::step_mode(mode,false); assert(mode==expected);
    }
    for (auto expected:{Mode::Halt,Mode::Slow,Mode::Fast,Mode::Fast}) {
        mode=drive::step_mode(mode,true); assert(mode==expected);
    }
    assert(!journey.start(t+700s)); // cannot jump Fast -> Reverse via C
    journey.stop(t+701s);assert(journey.mode()==Mode::Halt);
    journey.stop(t+702s);assert(journey.mode()==Mode::Parking);
    journey.stop(t+703s);assert(journey.mode()==Mode::Parking);
    assert(std::string(drive::journey_label(journey))=="WAIT");
    assert(journey.start(t+710s));assert(!journey.start(t+711s));
    assert(std::string(drive::journey_label(journey))=="AUTO");
    journey.stop(t+712s);journey.stop(t+713s);assert(journey.stopping());
    assert(std::string(drive::journey_label(journey))=="STOP REQ");
    journey.manual(Mode::Parking);assert(!journey.automatic()&&!journey.stopping());
    // The last public input is independent of the runner lifecycle.
    mm_input::Status input;
    assert(input.label(journey)=="WAIT");
    input.observe("RIGHT"); assert(input.label(journey)=="RIGHT");
    input.observe("DRIVE:FAST"); assert(input.label(journey)=="DRIVE:FAST");
    for(auto internal:{"", "WAIT:FAST", "CHECK:FACTORY", "HOST:JOURNAL", "HANDOFF"})
        input.observe(internal);
    input.observe("7",true); assert(input.label(journey)=="DRIVE:FAST");
    input.observe("C"); assert(journey.start(t+720s));
    assert(input.label(journey)=="C / AUTO");
    input.observe("s"); journey.stop(t+721s);
    assert(input.label(journey)=="s / STOP REQ");
    journey.manual(Mode::Parking);
    assert(input.label(journey)=="s");
    assert(mm_input::fit("DRIVE:FAST",8)=="DRIVE:F~");
    assert(mm_input::fit("LEFT",4)=="LEFT");
    assert(mm_input::fit("LEFT",0).empty());
    drive::StopGesture gesture;
    assert(!gesture.press(false,t));assert(!gesture.press(false,t+350ms));
    assert(gesture.press(false,t+750ms));assert(!gesture.press(false,t+751ms));
    assert(!gesture.press(false,t+1502ms));assert(!gesture.press(false,t+1600ms));
    gesture.clear();assert(!gesture.press(false,t+1650ms));
    assert(gesture.press(true,t+1651ms));assert(!gesture.press(false,t+1700ms));

    drive::Session session(0xffffffffu);
    drive::Command request;
    assert(!session.tick(t,true,request)); // opening a client sends no motion
    session.select(Mode::Reverse);assert(session.tick(t,true,request));
    assert(request.serial==1 && request.mode==Mode::Reverse && session.pending());
    assert(session.changing() && session.awaiting_telemetry(Mode::Parking));
    assert(!session.ack_late(t+499ms) && session.ack_late(t+500ms));
    auto reply=request;reply.serial++;reply.status=Status::Ok;
    assert(!session.observe(reply)); // stale reply
    reply=request;reply.mode=Mode::Slow;reply.status=Status::Ok;assert(!session.observe(reply));
    reply=request;reply.status=Status::Ok;
    assert(session.observe(reply)&&!session.pending());
    assert(!session.changing() && session.awaiting_telemetry(Mode::Parking));
    assert(!session.awaiting_telemetry(Mode::Reverse));
    assert(!session.tick(t+999ms,true,request));assert(session.tick(t+1s,true,request));
    assert(request.mode==Mode::Reverse&&request.serial==2);
    assert(session.pending()&&!session.changing()&&!session.awaiting_telemetry(Mode::Reverse));
    assert(!session.ack_late(t+1499ms)&&session.ack_late(t+1500ms));
    session.select(Mode::Fast); // do not overlap an outstanding request
    assert(session.changing());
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

    // Emergency Park queues ahead of all later motion and survives failure
    // of the current non-Park request without overlapping the relay slot.
    drive::Session emergency_session(100);
    emergency_session.select(Mode::Fast);
    assert(emergency_session.tick(t,true,request));
    emergency_session.select(Mode::Parking);
    assert(!emergency_session.tick(t+10ms,true,decoded));
    reply=request;reply.status=Status::Failed;
    assert(emergency_session.observe(reply));
    assert(emergency_session.tick(t+20ms,true,request)&&request.mode==Mode::Parking);
    reply=request;reply.status=Status::Ok;assert(emergency_session.observe(reply));
    assert(!emergency_session.active()&&emergency_session.awaiting_telemetry(Mode::Fast));
    assert(!emergency_session.awaiting_telemetry(Mode::Parking));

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
    for (std::size_t i=0;i<plain.size();++i) assert(plain[i].at==md[i].at&&plain[i].key==md[i].key&&plain[i].fixed_timeline&&md[i].fixed_timeline);
    assert(plain.front().key=="WAIT:READY"&&plain.back().key=="HOST:JOURNAL");
    // Page through the actual list, including short, partial and single-page terminals.
    {
        using namespace controller_ui;
        const int focus=tuning_index(controller::Target::Multimedia,controller::Knob::DemoCpu);
        assert(focus==21 && rows().size()==26);
        for(int height=24;height<=100;++height) {
            TuningTour tour;
            int visited=0, previous=-1;
            for(int ms=0;ms<=20000;ms+=50) {
                if(tour.tick(height,ms,18000,ms==0)) break;
                TuningPage page(height,tour.selected);
                if(previous==page.first) continue;
                assert(page.first==visited && page.top==0);
                assert(page.turn(-1)==std::max(0,previous));
                previous=page.first;
                visited=page.end;
            }
            assert(visited==static_cast<int>(rows().size()));
            assert(TuningPage(height,previous).turn(1)==previous);
            const TuningPage centered(height,focus,true);
            assert(centered.first<=focus && focus<centered.end);
            assert(centered.top+focus-centered.first==centered.capacity/2);
            assert(centered.top+centered.end-centered.first<=centered.capacity);
        }
        TuningTour tour;
        assert(!tour.tick(36,0,18000,true) && tour.selected==0);
        assert(!tour.tick(36,9000,18000,false) && tour.selected==14);
        assert(tour.tick(36,18000,18000,false));
        assert(!tour.tick(30,18001,18000,false) && tour.selected==0);
        auto cue=[&](const std::string &name) {
            auto it=std::find_if(plain.begin(),plain.end(),[&](const Step &s){return s.key==name;});
            assert(it!=plain.end());
            return it->at;
        };
        assert(cue("TUNE")<cue("TOUR:TUNING:18"));
        assert(cue("TOUR:TUNING:18")+18s<=cue("SAVE:presentation-baseline"));
        assert(cue("SAVE:presentation-baseline")<cue("FOCUS:MULTIMEDIA:CPU_MS"));
        assert(cue("FOCUS:MULTIMEDIA:CPU_MS")+7s<=cue("SET:MULTIMEDIA:CPU_MS:50"));
        assert(!v4_action("TOUR:TUNING:0") && !v4_action("TOUR:TUNING:46"));
        assert(!v4_action("FOCUS:MULTIMEDIA:CPU_MS:50"));
    }
    // Walk the bundled semantic drive commands, including the protective stop.
    mode=Mode::Parking;unsigned reverses=0,fasts=0,host_count=0;
    bool assist=false;
    for (const auto &step:plain) {
        Mode next;
        if(drive_action(step.key,next)) {
            assert(drive_allowed(mode,next,false,assist));
            if(next==Mode::Reverse&&mode!=next) ++reverses;
            if(next==Mode::Fast&&mode!=next) ++fasts;
            mode=next;
            if(next==Mode::Slow) assist=false;
        } else if(step.key=="WAIT:PA_STOP") {mode=Mode::Halt;assist=true;}
        else if(host_action(step.key)) {assert(mode==Mode::Parking);assert(step.key==host_actions().at(host_count++));}
    }
    assert(mode==Mode::Parking&&reverses==1&&fasts==3&&host_count==5);
    assert(!drive_allowed(Mode::Fast,Mode::Reverse,false,false));
    assert(!drive_allowed(Mode::Parking,Mode::Fast,false,false));
    assert(!drive_allowed(Mode::Halt,Mode::Reverse,false,true));
    assert(!drive_allowed(Mode::Slow,Mode::Parking,false,false));
    assert(drive_allowed(Mode::Halt,Mode::Parking,false,false));
    controller::Command tune;
    assert(tune_action("SET:QM:CPU_WEIGHT:31",tune)&&tune.value==31&&tune.target==controller::Target::Qm);
    assert(tune_action("SET:ENGINE:SHARED_MUTEX:2",tune)&&tune.value==2);
    demo_profiles::Operation op;std::string name;
    assert(profile_action("SAVE:presentation-baseline",op,name)&&op==demo_profiles::Operation::Save);
    assert(profile_action("LOAD:defaults",op,name)&&op==demo_profiles::Operation::Load);
    for(auto invalid:{"SET:QM:CPU_WEIGHT:101","SET:ENGINE:SHARED_MUTEX:3","SET:QM:CPU_MS:12",
        "SET:MULTIMEDIA:CPU_MS:-1","SET:ENGINE:CPU_MS:4294967296","SAVE:defaults","SAVE:../foo",
        "LOAD:/etc/passwd","HOST:SH","DRIVE:INVALID","WAIT:SHELL","PIN:1234"}) assert(!structured_valid(invalid));
    std::istringstream wrong_version("# auto-apps-controls: 2\nat 0 WAIT:PARK\n");
    assert(!parse(wrong_version,false,parsed,err));
    std::istringstream wrong_tail("# auto-apps-controls: 3\nat 0 WAIT:PARK\nat 1 HOST:STOP_QM\n");
    assert(!parse(wrong_tail,false,parsed,err));
    std::istringstream incomplete_tail("# auto-apps-controls: 3\nat 0 WAIT:PARK\nat 1 HOST:ROOT\n");
    assert(!parse(incomplete_tail,false,parsed,err));
    assert(key_valid("LEFT")&&key_valid("RIGHT")&&key_valid("S")&&key_valid("C"));
    for(auto reserved:{"A","a","D","d","Q","q","F6","F7"})assert(!key_valid(reserved));
    std::istringstream legacy("at 0 0\nat 5 C\n");
    assert(!parse(legacy,false,parsed,err)&&err.find("migrate")!=std::string::npos);
    for (auto bad:{"at -1 0","at 1 SHELL","at 1 Q","at 1 F6","at 1 + xyz","at 3 1\nat 2 2","at 1.1234 3"}) {
        std::istringstream in(std::string("# auto-apps-controls: 2\n")+bad);assert(!parse(in,false,parsed,err));
    }
    std::istringstream incomplete("```auto-apps-demo\n# auto-apps-controls: 2\nat 1 M\n");assert(!parse(incomplete,true,parsed,err));
    std::istringstream doc("intro\n```sh\nat 0 Q\n```\n```auto-apps-demo\n# auto-apps-controls: 2\nat 1 SPACE\nat 1.5 ENTER # cue\n```\ntext\n```auto-apps-demo\nat 3 s\n```\n");
    assert(parse(doc,true,parsed,err)&&parsed.size()==3);
    Runner unloaded({});assert(!unloaded.loaded()&&unloaded.status_label().empty());
    unloaded.toggle(t);assert(!unloaded.active()&&unloaded.status_label().empty());
    Runner runner(parsed);assert(runner.state()==Runner::State::Ready&&!runner.due(t,key));
    assert(runner.loaded()&&runner.status_label()=="DEMO:READY 0/3");
    runner.toggle(t);assert(!runner.due(t+999ms,key));assert(runner.due(t+1s,key)&&key=="SPACE");
    runner.pause(t+1200ms);assert(!runner.due(t+99s,key));assert(runner.status_label()=="DEMO:PAUSE 1/3");
    runner.toggle(t+10s);assert(!runner.due(t+10299ms,key));assert(runner.due(t+10300ms,key)&&key=="ENTER");
    assert(!runner.due(t+11799ms,key));assert(runner.due(t+11800ms,key)&&key=="s");
    assert(runner.finish()&&runner.state()==Runner::State::Done);assert(runner.status_label()=="DEMO:DONE 3/3");
    runner.toggle(t+20s);assert(!runner.due(t+24s,key)&&runner.state()==Runner::State::Paused);
    runner.toggle(t+30s);assert(runner.due(t+30s,key)&&key=="SPACE");
    runner.abort();assert(!runner.due(t+31s,key));
    // A due cue waits on actual state instead of becoming a late burst;
    // manual pause freezes both the presentation and its wait timeout.
    Runner blocked({{1s,"WAIT:PARK"},{3s,"M"}});blocked.toggle(t);
    assert(blocked.time_due(t+1s)&&blocked.defer(t+1s));
    assert(blocked.status_label()=="DEMO:WAIT 0/2");
    blocked.pause(t+5s);blocked.toggle(t+100s);
    assert(blocked.defer(t+110s));
    assert(blocked.due(t+110s,key)&&key=="WAIT:PARK");
    assert(!blocked.due(t+111s,key));assert(blocked.due(t+112s,key)&&key=="M");
    Runner timeout({{0ms,"WAIT:PARK"}});timeout.toggle(t);
    assert(timeout.defer(t)&&timeout.defer(t+60s)&&!timeout.defer(t+60001ms));
    // v4 uses available slack and does not shift every later action.
    std::istringstream v4("# auto-apps-controls: 4\nat 0 WAIT:READY\nat 5 HOLD:6\nat 15 SLIDE:cpu-comparison:0,1\n");
    assert(parse(v4,false,parsed,err)&&parsed.size()==3&&parsed[0].fixed_timeline);
    Runner fixed(parsed);fixed.toggle(t);
    assert(fixed.defer(t));assert(fixed.due(t+3s,key)&&key=="WAIT:READY");
    assert(!fixed.time_due(t+4s)&&fixed.time_due(t+5s));
    assert(fixed.defer(t+5s)&&fixed.due(t+11s,key)&&key=="HOLD:6");
    assert(!fixed.time_due(t+14s));assert(fixed.due(t+15s,key)&&key=="SLIDE:cpu-comparison:0,1");
    Runner late({{0ms,"WAIT:READY",true},{1s,"M",true}});late.toggle(t);
    assert(late.defer(t));assert(late.due(t+4s,key));
    assert(late.pause_if_late(t+4s)&&late.state()==Runner::State::Paused);
    assert(!late.due(t+5s,key));late.toggle(t+10s);assert(late.due(t+10s,key)&&key=="M");
    // Named gate resets to the authored anchor, including when a prior
    // operation consumed all slack. Resume does not replay a late backlog.
    Runner named({{5s,"SYNC:PROFILES",true},{5s,"VIEW:RESOURCE",true},{8s,"HOLD:6",true}});
    named.toggle(t);assert(!named.pause_if_late(t+12s));
    assert(named.due(t+12s,key)&&key=="SYNC:PROFILES");
    named.pause_at(t+12s,5s);assert(named.elapsed(t+80s)==5s);
    named.toggle(t+80s);assert(named.due(t+80s,key)&&key=="VIEW:RESOURCE");
    assert(!named.time_due(t+82s)&&named.time_due(t+83s));
    // A named authentication chapter is consumed with the view/tune cue.
    // Already granted sessions take the same single gate as fresh PIN entry.
    Runner auth({{5s,"VIEW:CPU",true},{5s,"SYNC:CONTROLLER_PIN",true},{7s,"HOLD:6",true}});
    auth.toggle(t);assert(auth.due(t+5s,key)&&key=="VIEW:CPU");
    assert(!auth.consume_auth_sync(t+5s,5s,"TUNING_PIN"));
    assert(!auth.consume_auth_sync(t+5s,4s,"CONTROLLER_PIN"));
    assert(auth.consume_auth_sync(t+5s,5s,"CONTROLLER_PIN"));
    assert(auth.next()==2&&auth.state()==Runner::State::Paused&&auth.elapsed(t+80s)==5s);
    assert(!auth.consume_auth_sync(t+80s,5s,"CONTROLLER_PIN"));
    auth.toggle(t+80s);assert(!auth.time_due(t+81s)&&auth.due(t+82s,key)&&key=="HOLD:6");
    Runner tune_auth({{1s,"TUNE",true},{1s,"SYNC:TUNING_PIN",true},{3s,"HOLD:6",true}});
    tune_auth.toggle(t);assert(tune_auth.due(t+1s,key)&&key=="TUNE");
    assert(tune_auth.consume_auth_sync(t+1s,1s,"TUNING_PIN"));
    tune_auth.toggle(t+20s);assert(tune_auth.due(t+22s,key)&&key=="HOLD:6");
    // Keep these checks active in Release builds (NDEBUG).
    auto verify=[](bool pass){if(!pass)throw std::runtime_error("unattended presentation regression");};
    Runner auto_auth({{5s,"VIEW:CPU",true},{5s,"SYNC:CONTROLLER_PIN",true},{7s,"HOLD:6",true}},true);
    auto_auth.toggle(t);verify(auto_auth.due(t+5s,key)&&key=="VIEW:CPU");
    verify(auto_auth.consume_auth_sync(t+5s,5s,"CONTROLLER_PIN"));
    verify(auto_auth.active()&&auto_auth.next()==2);
    auto_auth.chapter(t+9s,5s);
    verify(!auto_auth.time_due(t+10s)&&auto_auth.due(t+11s,key)&&key=="HOLD:6");
    verify(auto_auth.finish());
    Runner continuous({{10s,"VIEW:MONITOR",true}},true);
    continuous.toggle(t);
    continuous.chapter(t+5100ms,5s,true);
    continuous.chapter(t+8300ms,8s,true);
    verify(continuous.due(t+10s,key) && key=="VIEW:MONITOR");
    Runner auto_tune({{1s,"TUNE",true},{1s,"SYNC:TUNING_PIN",true},{3s,"HOLD:6",true}},true);
    auto_tune.toggle(t);verify(auto_tune.due(t+1s,key));
    verify(auto_tune.consume_auth_sync(t+1s,1s,"TUNING_PIN")&&auto_tune.active());
    auto_tune.chapter(t+10s,1s);verify(auto_tune.due(t+12s,key));
    Runner auto_late({{1s,"VIEW:CPU",true},{2s,"HOLD:6",true}},true);
    auto_late.toggle(t);verify(auto_late.pause_if_late(t+4s)&&auto_late.active());
    verify(auto_late.recover_late(t+4s)&&auto_late.due(t+4s,key));
    verify(auto_late.pause_if_late(t+8s)&&!auto_late.recover_late(t+8s));
    auto_late.pause(t+8s);verify(auto_late.state()==Runner::State::Aborted);
    using T=controller::Target;
    const std::array<T,4> order{{T::Engine,T::Sensors,T::Qm,T::Multimedia}};
    verify(controller_ui::display_targets()==order);
    for(unsigned i=0;i<order.size();++i) {
        verify(controller_ui::display_node(i)==static_cast<unsigned>(order[i]));
        verify(controller_ui::display_x(i)+controller_ui::kTableValueWidth<=controller_ui::kTableMinCols);
    }
    controller::Node qm{};
    verify(controller_ui::qm_resource_access(qm,false)=="--");
    qm.statuses[0]=controller::Status::Unavailable;
    verify(controller_ui::qm_resource_access(qm,true)=="UNAVAILABLE");
    qm.available=true;qm.age_ms=0;
    verify(controller_ui::qm_resource_access(qm,true)=="ACCESSIBLE");
    assert(sync_action("SYNC")&&sync_action("SYNC:ROOT_HANDOFF"));
    for(auto invalid:{"SYNC:","SYNC:../x","SYNC:a","SYNC:AAAAAAAAAAAAAAAAAAAAAAAAA"}) assert(!sync_action(invalid));
    std::uint32_t seconds; unsigned slot;
    assert(hold_action("HOLD:6",seconds)&&seconds==6);
    MeasurementCue cue; assert(measure_action("MEASURE:2:30:C_Isolated",cue)&&cue.cell==2&&cue.duration_ms==30000);
    assert(measurement_wait("WAIT:MEASURE:1",slot)&&slot==1);
    assert(background_tune("BG:SET:QM:CPU_WEIGHT:31",tune)&&tune.value==31);
    assert(slide_action("SLIDE:MUTEX")&&!slide_action("SLIDE:../x"));
    for(auto invalid:{"HOLD:0","HOLD:46","HOLD:1.5","BG:SET:QM:CPU_WEIGHT:101","MEASURE:D","WAIT:MEASURE_D","MEASURE:10:30:A","MEASURE:0:0:A","SLIDE:cpu-comparison:0,0","PREFETCH:SLIDE:../bad","SLIDE:/etc/passwd","BG:HOST:STOP_QM"}) assert(!v4_action(invalid));
    std::istringstream old_v3("# auto-apps-controls: 3\nat 0 BG:SET:QM:CPU_WEIGHT:31\n");assert(!parse(old_v3,false,parsed,err));
    std::cout<<"ATD1 protocol, Engine lease, UI journey/session and identical demo timelines passed\n";
}
