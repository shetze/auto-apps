#include "controller-protocol.hpp"
#include "controller-systemd.hpp"
#include "controller-agent-scope.hpp"
#include "controller-ui-state.hpp"
#include "demo-tuning.hpp"
#include "fast-warning.hpp"
#include <cassert>
#include <iostream>
#include <numeric>

int main() {
    using namespace controller;
    using D=controller_ui::Diagnostic;
    assert(!controller_ui::diagnostic_supported(Target::Qm,D::BasicHealth));
    assert(!controller_ui::diagnostic_supported(Target::Qm,D::WorkerShare));
    assert(!controller_ui::diagnostic_supported(Target::Qm,D::SharedMutex));
    assert(controller_ui::diagnostic_supported(Target::Sensors,D::BasicHealth));
    assert(controller_ui::diagnostic_supported(Target::Sensors,D::WorkerShare));
    assert(!controller_ui::diagnostic_supported(Target::Sensors,D::JobWindow));
    assert(!controller_ui::diagnostic_supported(Target::Sensors,D::SharedMutex));
    assert(controller_ui::diagnostic_supported(Target::Engine,D::JobWindow));
    assert(controller_ui::diagnostic_supported(Target::Multimedia,D::SharedMutex));
    Node health;
    assert(!controller_ui::diagnostic_fresh(health,true,true));
    health.available=1; health.health=1; health.age_ms=0;
    assert(controller_ui::diagnostic_fresh(health,true,true));
    assert(!controller_ui::diagnostic_fresh(health,true,false));
    health.health=4;
    assert(!controller_ui::diagnostic_fresh(health,true,true));
    Command set{15, Target::Qm, Knob::MemoryMax, 40, Status::Pending};
    assert(valid(set));
    auto raw = encode(set);
    const Bytes expected_command{0x41,0x54,0x43,0x31, 0,0,0,15, 0,0,0,0,
                                 0,0,0,1, 0,0,0,40, 0,0,0,5};
    assert(raw == expected_command && raw.size() == kCommandBytes);
    Command got;
    auto obsolete_command=raw; obsolete_command.insert(obsolete_command.begin()+4,{0,0,0,1});
    assert(!decode(obsolete_command.data(),obsolete_command.size(),got));
    assert(decode(raw.data(),raw.size(),got));
    assert(got.serial == 15 && got.value == 40 && got.target == Target::Qm);
    set.value = 41; assert(!valid(set));
    set.value = 19; assert(!valid(set));
    set.value = 20; assert(valid(set));
    set.knob = Knob::DemoCpu; assert(!valid(set));
    set.target = Target::Multimedia; set.value = 2000; assert(valid(set));
    set.value = 2001; assert(!valid(set));
    set.target = Target::Sensors; set.value = 300; assert(valid(set));
    set.knob = Knob::DemoMutex; set.value = 2; assert(!valid(set));
    set.value = 1; assert(valid(set));
    raw = encode(set);
    auto short_data = raw; short_data.pop_back();
    assert(!decode(short_data.data(), short_data.size(), got));
    raw[0] = 0;
    assert(!decode(raw.data(),raw.size(),got));
    Command toggle{16,Target::Controller,Knob::AutoLoad,1,Status::Pending};
    assert(valid(toggle)); raw=encode(toggle);
    assert(decode(raw.data(),raw.size(),got) && got.target==Target::Controller && got.knob==Knob::AutoLoad && got.value==1);
    toggle.value=2; assert(!valid(toggle));
    toggle.value=0; assert(valid(toggle));
    assert(!controller_agent_scope::allowed(toggle,controller_agent_scope::Scope::Root));
    assert(!controller_agent_scope::allowed(toggle,controller_agent_scope::Scope::Qm));
    toggle.target=Target::Engine; assert(!valid(toggle)); raw=encode(toggle);
    assert(!decode(raw.data(),raw.size(),got));
    toggle.target=Target::Controller; toggle.knob=Knob::CpuWeight;
    assert(!valid(toggle)); raw=encode(toggle); assert(!decode(raw.data(),raw.size(),got));
    Snapshot s;
    s.auto_enabled=1;
    s.sequence = 128;
    s.tuning_enabled = 1;
    s.auto_baseline = 150;
    s.auto_current = 75;
    s.auto_last_from = 150;
    s.auto_last_to = 75;
    s.auto_last_reason = 1;
    s.auto_pending = 0;
    s.auto_restores = 0;
    s.last = set;
    s.nodes[0].available = 1;
    s.nodes[0].values[0] = 40;
    s.nodes[0].statuses[0] = Status::Ok;
    s.nodes[1].parent_mask=3;
    s.nodes[1].cpu.window_valid=1; s.nodes[1].cpu.period_ms=100; s.nodes[1].cpu.deadline_ms=100;
    s.nodes[1].cpu.runqueue_ms=168; s.nodes[1].cpu.work_total=10;
    s.nodes[1].values[index(Knob::SharedMutex)]=2;
    s.nodes[1].statuses[index(Knob::SharedMutex)]=Status::Ok;
    s.nodes[1].shared_mutex.valid=1; s.nodes[1].shared_mutex.available=1;
    s.nodes[1].shared_mutex.contentions=18;
    auto bytes = encode(s);
    assert(bytes.size() == kSnapshotBytes);
    Snapshot decoded;
    assert(decode_snapshot(bytes.data(), bytes.size(), decoded));
    assert(decoded.sequence == 128 && decoded.tuning_enabled == 1 && decoded.auto_enabled==1);
    assert(decoded.nodes[1].values[index(Knob::SharedMutex)]==2 && decoded.nodes[1].shared_mutex.contentions==18);
    assert(kNodeBytes == 228 && kSnapshotBytes == 984);
    assert(get(bytes.data()) == 0x41545331u && get(bytes.data()+4) == 128);
    assert(get(bytes.data()+8+4*kNodeBytes) == kMagic);
    assert(encode(decoded) == bytes);
    Snapshot old;
    // Reject obsolete message types, even with the current exact length.
    for (auto digit : {0x33,0x34,0x35,0x36}) {
        auto obsolete=bytes; obsolete[2]='C'; obsolete[3]=digit;
        assert(!decode_snapshot(obsolete.data(),obsolete.size(),old));
    }
    assert(!decode_snapshot(nullptr,bytes.size(),old));
    assert(!decode_snapshot(bytes.data(),bytes.size()-1,old));
    auto extra=bytes; extra.push_back(0);
    assert(!decode_snapshot(extra.data(),extra.size(),old));
    auto bad_mutex=bytes; bad_mutex[8+ kNodeBytes + (3+7)*4+3]=3;
    assert(!decode_snapshot(bad_mutex.data(),bad_mutex.size(),old));
    auto bad_metrics=bytes; bad_metrics[8+kNodeBytes+(kNodeBytes-demo_mutex::kWords*4)+3]=2;
    assert(!decode_snapshot(bad_metrics.data(),bad_metrics.size(),old));
    auto bad_status=bytes; bad_status[8+(3+8)*4+3]=9;
    assert(!decode_snapshot(bad_status.data(),bad_status.size(),old));
    auto bad_command=bytes; bad_command[8+kNodeCount*kNodeBytes]=0;
    assert(!decode_snapshot(bad_command.data(),bad_command.size(),old));
    auto corrupt=bytes; corrupt.back()=2;
    assert(!decode_snapshot(corrupt.data(),corrupt.size(),old));
    s.last={17,Target::Controller,Knob::AutoLoad,0,Status::Ok}; s.auto_enabled=0;
    auto switched=encode(s);
    assert(decode_snapshot(switched.data(),switched.size(),old) && old.auto_enabled==0 && old.last.knob==Knob::AutoLoad);
    assert(decoded.nodes[0].values[0] == 40);
    assert(decoded.auto_baseline == 150 && decoded.auto_current == 75);
    assert(decoded.auto_last_reason == 1);
    assert(decoded.nodes[0].statuses[0] == Status::Ok);
    assert(decoded.nodes[1].parent_mask==3 && decoded.nodes[1].cpu.window_valid==1);
    assert(decoded.nodes[1].cpu.period_ms==100 && decoded.nodes[1].cpu.runqueue_ms==168);
    ResourceQuery query{123,Target::Engine}, query2;
    auto qbytes=encode(query);
    assert(qbytes.size()==12 && decode_resource_query(qbytes.data(),qbytes.size(),query2));
    assert(query2.serial==123 && query2.target==Target::Engine);
    assert(!decode_resource_query(qbytes.data(),qbytes.size()-1,query2));
    ResourceReply reply; reply.query=query; reply.parent_mask=3;
    reply.values={{0,1000,2}}; reply.statuses.fill(Status::Ok);
    auto rbytes=encode(reply); ResourceReply reply2;
    assert(rbytes.size()==40 && decode_resource_reply(rbytes.data(),rbytes.size(),reply2));
    assert(reply2.parent_mask==3 && reply2.values[2]==2 && reply2.statuses[0]==Status::Ok);
    assert(!decode_resource_reply(rbytes.data(),rbytes.size()-1,reply2));
    assert(controller_systemd::parent_group("/system.slice/engine.service")=="/system.slice");
    assert(controller_systemd::parent_group("/engine.service")=="/");
    // qmc-based QM is a peer of system.slice, not a child of it.
    assert(controller_systemd::parent_group("/qm.service")=="/");
    assert(controller_systemd::parent_group("/qm.service/payload")=="/qm.service");
    assert(controller_systemd::parent_group("/").empty());
    controller_ui::Row affinity{Target::Engine,Knob::Affinity,1};
    assert(controller_ui::adjust(affinity,1,1,3)==2);
    assert(controller_ui::adjust(affinity,2,1,3)==3);
    assert(controller_ui::adjust(affinity,1,1,1)==1);
    controller_ui::Row cpu{Target::Engine,Knob::DemoCpu,5};
    assert(controller_ui::adjust(cpu,25,-1,3,100)==20);
    assert(controller_ui::adjust(cpu,98,1,3,100)==100);
    demo_tuning::Runtime bounded_runtime({50,10,0,0},100);
    Command shared_cmd{12,Target::Engine,Knob::SharedMutex,2,Status::Pending};
    assert(valid(shared_cmd));raw=encode(shared_cmd);assert(decode(raw.data(),raw.size(),got)&&got.knob==Knob::SharedMutex);
    shared_cmd.target=Target::Sensors;assert(!valid(shared_cmd));
    shared_cmd.target=Target::Qm;assert(!valid(shared_cmd));
    assert(bounded_runtime.apply(Knob::SharedMutex,2,pthread_self())==Status::Unavailable);
    assert(bounded_runtime.apply(Knob::SharedMutex,2,pthread_self(),false,true)==Status::Ok);
    assert(bounded_runtime.read().shared_mutex==2);
    assert(bounded_runtime.apply(Knob::SharedMutex,3,pthread_self(),false,true)==Status::Invalid);
    assert(bounded_runtime.apply(Knob::SharedMutex,0,pthread_self())==Status::Ok);
    assert(bounded_runtime.apply(Knob::DemoCpu,101,pthread_self())==Status::Invalid);
    assert(bounded_runtime.apply(Knob::DemoCpu,0,pthread_self())==Status::Ok);
    assert(controller_ui::format(Knob::CpuWeight, 0, Target::Qm) == "idle");
    assert(controller_ui::format(Knob::CpuWeight, 0xfffffffeu, Target::Engine) == "default (100)");
    assert(controller_ui::with_status(Knob::DemoCpu, 0xffffffffu, Target::Engine, Status::Timeout) == "-- (TIMEOUT)");
    bytes[kSnapshotBytes-5] = 9; // arbitrary auto_last_to is still valid
    assert(decode_snapshot(bytes.data(), bytes.size(), decoded));
    bytes[0] = 3;
    assert(!decode_snapshot(bytes.data(), bytes.size(), decoded));
    assert(controller_systemd::cpu_weight("idle") == 0);
    assert(controller_systemd::cpu_weight_assignment(0) == "CPUWeight=idle");
    assert(controller_systemd::cpu_weight_assignment(1) == "CPUWeight=1");
    for (auto t : {Target::Qm, Target::Engine, Target::Multimedia, Target::Sensors}) {
        Command idle{42, t, Knob::CpuWeight, 0, Status::Pending};
        assert(valid(idle));
        auto row = *std::find_if(controller_ui::rows().begin(), controller_ui::rows().end(), [t](const controller_ui::Row &r) {
            return r.target == t && r.knob == Knob::CpuWeight;
        });
        assert(controller_ui::adjust(row, 11, -1) == 1);
        assert(controller_ui::adjust(row, 1, -1) == 0);
        assert(controller_ui::adjust(row, 0, -1) == 0);
        assert(controller_ui::adjust(row, 0, +1) == 1);
    }
    assert(controller_systemd::cpu_weight("[not set]") == 0xfffffffeu);
    assert(controller_systemd::cpu_weight("50") == 50);
    assert(controller_systemd::cpu_weight("not an int") == 0xffffffffu);
    using controller_agent_scope::Scope;
    assert(controller_agent_scope::unit_name(Target::Multimedia, Scope::Qm) ==
           std::string("multimedia.service"));
    assert(controller_agent_scope::unit_name(Target::Multimedia, Scope::Root) == nullptr);
    assert(controller_agent_scope::unit_name(Target::Engine, Scope::Qm) == nullptr);
    Command qm_read{123, Target::Multimedia, Knob::CpuWeight, 0, Status::Unknown};
    assert(controller_agent_scope::allowed(qm_read, Scope::Qm));
    qm_read.target = Target::Qm;
    assert(!controller_agent_scope::allowed(qm_read, Scope::Qm));
    qm_read.knob = Knob::RtPriority;
    assert(!controller_agent_scope::allowed(qm_read, Scope::Root));
    assert(controller_systemd::is_unit("engine.service"));
    assert(!controller_systemd::is_unit("sshd.service"));
    assert(!controller_systemd::is_unit("../../etc/passwd"));
    assert(controller_systemd::cg_path("/system.slice/qm.service"));
    assert(controller_systemd::cg_path("/qm.service"));
    assert(!controller_systemd::cg_path("/tmp/../../etc"));
    std::uint32_t mask = 0;
    assert(controller_systemd::cpu_mask("0-3,5,7", mask));
    assert(mask == 0xafu);
    assert(controller_systemd::mask_list(mask) == "0,1,2,3,5,7");
    assert(!controller_systemd::cpu_mask("0-64", mask));
    assert(!controller_systemd::cpu_mask("1-0", mask));
    assert(!controller_systemd::cpu_mask("0;rm -rf /", mask));
    auto &rows = controller_ui::rows();
    assert(rows.size() == 26);
    for (auto row : rows) {
        std::uint32_t val = row.target == Target::Qm && row.knob == Knob::MemoryMax
                ? 40 : 0;
        for (int i=0;i<5;++i) {
            val = controller_ui::adjust(row, val, +1);
            Command test{1,row.target,row.knob,val,Status::Pending};
            assert(controller::valid(test));
        }
    }
    const auto picture = fast_warning::artwork();
    assert(picture.size() == 13);
    assert(std::all_of(picture.begin(), picture.end(), [](const std::string &l) {
        return l.size() == 58 && (l[0] == '+' || l[0] == '|') &&
               (l[57] == '+' || l[57] == '|');
    }));
    assert(std::accumulate(picture.begin(),picture.end(),std::string{}).find("VIDEO DISABLED")
           != std::string::npos);
    auto text = std::accumulate(picture.begin(), picture.end(), std::string{});
    assert(text.find("DEAKTIVIERT") == std::string::npos);
    assert(text.find("SICHERHEIT") == std::string::npos);
    demo_tuning::Runtime runtime({400,10,1,0});
    assert(runtime.read().cpu_ms == 400 && runtime.read().ram_mib == 10);
    assert(runtime.apply(Knob::DemoCpu, 120, pthread_self()) == Status::Ok);
    assert(runtime.read().cpu_ms == 120);
    assert(runtime.apply(Knob::DemoCpu, 2001, pthread_self()) == Status::Invalid);
    assert(runtime.apply(Knob::DemoMutex, 0, pthread_self()) == Status::Ok);
    assert(runtime.apply(Knob::DemoRam, 512, pthread_self()) == Status::Ok);
    assert(runtime.apply(Knob::RtPriority, 1, pthread_self()) == Status::Denied);
    assert(runtime.value(Knob::DemoRam) == 512);
    assert(runtime.value(Knob::MemoryMax) == 0xffffffffu);
    std::cout << "controller protocol, safety bounds, UI and tuning: PASS\n";
}
