#include "demo-profile-store.hpp"
#include "controller-profile-ui.hpp"
#include <cassert>
#include <iostream>
#include <cstdlib>

int main(int argc,char **argv) {
    using namespace demo_profiles;
    Config c, parsed;
    assert(argc>=2 && read(argv[1],c));
    const auto text=serialize(c);
    assert(c.valid() && parse(text,parsed) && serialize(parsed)==text);
    assert(c.auto_load_enabled==0 && c.get(Target::Engine,Knob::DemoCpu)==80);
    assert(Config{}.auto_load_enabled==0 && Config{}.get(Target::Engine,Knob::DemoCpu)==80);
    auto old=text;
    old.replace(old.find("version=3"),9,"version=2");
    for(auto line:{std::string("engine.shared_mutex=0\n"),std::string("multimedia.shared_mutex=0\n")}) old.erase(old.find(line),line.size());
    assert(parse(old,parsed) && parsed.values[1][7]==0 && parsed.values[2][7]==0);
    old.replace(old.find("version=2"),9,"version=1");
    old.erase(old.find("controller.auto_load_enabled=0\n"),std::string("controller.auto_load_enabled=0\n").size());
    old.replace(old.find("engine.cpu_ms=80"),16,"engine.cpu_ms=50");
    assert(parse(old,parsed) && parsed.auto_load_enabled==0 && parsed.values[1][3]==50);
    assert(serialize(parsed).find("version=3\n")==0);
    auto mutex_enabled=c;mutex_enabled.values[1][7]=1;mutex_enabled.values[2][7]=2;
    assert(parse(serialize(mutex_enabled),parsed) && parsed.get(Target::Multimedia,Knob::SharedMutex)==2);
    mutex_enabled.values[2][7]=3;assert(!parse(serialize(mutex_enabled),parsed));
    auto missing=text;missing.erase(missing.find("engine.shared_mutex=0\n"),std::string("engine.shared_mutex=0\n").size());
    assert(!parse(missing,parsed));
    auto incomplete=text;
    incomplete.erase(incomplete.find("controller.auto_load_enabled=0\n"),std::string("controller.auto_load_enabled=0\n").size());
    assert(!parse(incomplete,parsed));
    assert(!parse(old+"controller.auto_load_enabled=1\n",parsed));
    auto on=c; on.auto_load_enabled=1;
    assert(parse(serialize(on),parsed) && parsed.auto_load_enabled==1 && on.same_startup(c));
    on.auto_load_enabled=2; assert(!parse(serialize(on),parsed));
    assert(!parse(text+"engine.cpu_ms=50\n",parsed));
    assert(!parse(text.substr(0,text.find("engine.allow_rt=")),parsed));
    assert(!parse(text+"unknown=1\n",parsed));
    auto modified=c; modified.values[1][3]=c.engine_period+1;
    assert(!modified.valid() && !parse(serialize(modified),parsed));
    modified=c; modified.values[0][2]=1;modified.values[2][2]=2;
    assert(!modified.valid());
    modified=c; modified.values[2][6]=5;
    assert(!modified.valid());
    for (auto s:{"","../defaults","a/b","controller-password.hash","qm-partition",".hidden","a b"}) assert(!valid_name(s));
    assert(valid_name("defaults") && valid_name("Bare-Metal_90"));
    Packet p{7,Operation::Save,Status::Pending,"demo",text}, reply;
    auto bytes=encode(p); assert(decode(bytes.data(),bytes.size(),reply) && reply.data==text);
    bytes.push_back(0);assert(!decode(bytes.data(),bytes.size(),reply));
    std::vector<std::string> names; assert(!list_names("defaults\n../x\n", names));
    controller::Snapshot state;
    for(unsigned t=0;t<4;++t){
        auto &n=state.nodes[t]; n.available=1;n.age_ms=0;n.parent_mask=3;n.statuses.fill(Status::Ok);
        for(unsigned k=0;k<count(t);++k)n.values[k]=c.values[t][k];
        if(!n.values[2])n.values[2]=3;
    }
    auto saved=c;
    assert(snapshot_values(state,saved));
    assert(saved.values[0][2]==3 && saved.auto_load_enabled==0);
    state.nodes[1].values[7]=2;assert(snapshot_values(state,saved)&&saved.values[1][7]==2);
    state.nodes[1].statuses[7]=Status::Timeout;assert(!snapshot_values(state,saved));
    state.nodes[1].statuses[7]=Status::Ok;state.nodes[1].values[7]=0;
    state.auto_enabled=1; assert(snapshot_values(state,saved) && saved.auto_load_enabled==1);
    state.auto_enabled=0xffffffffu; assert(!snapshot_values(state,saved));
    state.auto_enabled=0;
    state.nodes[1].statuses[4]=Status::Timeout;assert(!snapshot_values(state,saved));
    state.nodes[1].statuses[4]=Status::Ok;
    state.nodes[0].values[2]=2;state.nodes[2].parent_mask=2;
    std::vector<controller::Command> commands;
    auto wanted=c;wanted.values[0][2]=1;wanted.values[2][2]=1;wanted.values[1][3]=90;wanted.values[1][7]=2;wanted.values[2][7]=1;
    assert(plan(wanted,c,state,commands));
    assert(commands.front().target==Target::Qm && commands.front().knob==Knob::Affinity && commands.front().value==3);
    assert(commands.back().target==Target::Qm && commands.back().knob==Knob::Affinity && commands.back().value==1);
    state.auto_enabled=1;
    auto enabled_profile=wanted; enabled_profile.auto_load_enabled=1;
    assert(plan(enabled_profile,c,state,commands));
    assert(commands.front().target==Target::Controller && commands.front().knob==Knob::AutoLoad && commands.front().value==0);
    assert(commands.back().target==Target::Controller && commands.back().value==1);
    assert(plan(wanted,c,state,commands) && commands.front().target==Target::Controller && commands.back().target==Target::Qm);
    state.auto_enabled=0;
    assert(plan(enabled_profile,c,state,commands) && commands.back().target==Target::Controller && commands.back().value==1);
    state.auto_pending=1; assert(!plan(enabled_profile,c,state,commands)); state.auto_pending=0;
    modified=wanted;modified.engine_period=200;assert(!plan(modified,c,state,commands));
    modified=wanted;modified.values[1][2]=4;assert(!plan(modified,c,state,commands));
    // Exercise the real asynchronous UI flow and read-back gating.
    controller_ui::Profiles ui;
    auto now=controller_ui::Profiles::Time{};
    std::uint32_t serial=10;
    Packet pending;controller::Command pending_cmd;
    unsigned sent=0;
    auto send=[&](const Packet &v){pending=v;};
    auto tune=[&](const controller::Command &v){pending_cmd=v;++sent;};
    ui.begin_save();for(char ch:std::string("test"))ui.append(ch);
    ui.confirm(now,serial,send);assert(pending.op==Operation::Save&&pending.name=="test");
    reply=pending;reply.status=Status::Ok;
    assert(ui.receive(reply,c,state,now,serial,tune)&&!ui.open());
    assert(ui.persisted_generation()==1);
    ui.begin_load(now,serial,send);reply=pending;reply.status=Status::Ok;reply.data="defaults\ntest\n";
    assert(ui.receive(reply,c,state,now,serial,tune));ui.move(1);ui.confirm(now,serial,send);
    assert(pending.name=="test" && pending.op==Operation::Load);
    reply=pending;reply.status=Status::Ok;reply.data=serialize(wanted);
    assert(ui.receive(reply,c,state,now,serial,tune)&&sent==1);
    state.last=pending_cmd;state.last.status=Status::Ok;
    assert(ui.tick(state,now,serial,tune)&&sent==2);
    state.last=pending_cmd;state.last.status=Status::Failed;
    assert(ui.tick(state,now,serial,tune)&&!ui.open()&&sent==2);
    assert(ui.message().find("partially applied")!=std::string::npos);
    assert(ui.persisted_generation()==1);
    state.last.status=Status::Ok;
    ui.begin_load(now,serial,send);reply=pending;reply.status=Status::Ok;reply.data="test\n";
    assert(ui.receive(reply,c,state,now,serial,tune));ui.confirm(now,serial,send);
    reply=pending;reply.status=Status::Ok;reply.data=serialize(wanted);assert(ui.receive(reply,c,state,now,serial,tune));
    while(ui.open()){state.last=pending_cmd;state.last.status=Status::Ok;assert(ui.tick(state,now,serial,tune));}
    assert(ui.message().find("Loaded profile test")!=std::string::npos);
    assert(ui.persisted_generation()==2);
    // Named scripted operations use the existing asynchronous protocol,
    // never a guessed list index or an executable/path payload.
    assert(!ui.begin_named(Operation::Save,"defaults",now,serial,send));
    assert(!ui.begin_named(Operation::Load,"../escape",now,serial,send));
    assert(ui.begin_named(Operation::Save,"presentation-isolated",now,serial,send));
    assert(pending.name=="presentation-isolated"&&pending.op==Operation::Save);
    assert(!ui.begin_named(Operation::Load,"test",now,serial,send));
    reply=pending;reply.status=Status::Failed;
    assert(ui.receive(reply,c,state,now,serial,tune)&&!ui.open()&&ui.persisted_generation()==2);
    assert(ui.begin_named(Operation::Load,"presentation-isolated",now,serial,send));
    reply=pending;reply.status=Status::Ok;reply.data=serialize(wanted);
    assert(ui.receive(reply,c,state,now,serial,tune));
    while(ui.open()){state.last=pending_cmd;state.last.status=Status::Ok;assert(ui.tick(state,now,serial,tune));}
    assert(ui.persisted_generation()==3);
    // Root-only filesystem store. No arbitrary names or symlinks.
    if(geteuid()==0){
        char tmp[]="/tmp/auto-apps-profile-test-XXXXXX";assert(mkdtemp(tmp));
        auto path=std::string(tmp);
        auto a=storage(p,tmp);assert(a.status==Status::Ok);
        assert(storage({8,Operation::Load,Status::Pending,"demo",{}},tmp).data==text);
        assert(storage({9,Operation::List,Status::Pending,"",{}},tmp).data=="demo\n");
        auto enabled=c; enabled.auto_load_enabled=1;
        assert(storage({13,Operation::Save,Status::Pending,"demo",serialize(enabled)},tmp).status==Status::Ok);
        assert(parse(storage({14,Operation::Load,Status::Pending,"demo",{}},tmp).data,parsed) && parsed.auto_load_enabled==1);
        struct stat st{};assert(stat((path+"/demo").c_str(),&st)==0&&(st.st_mode&0777)==0600);
        assert(symlink("demo",(path+"/link").c_str())==0);
        assert(storage({10,Operation::Save,Status::Pending,"link",text},tmp).status!=Status::Ok);
        assert(storage({11,Operation::Load,Status::Pending,"link",{}},tmp).status!=Status::Ok);
        assert(storage({12,Operation::Save,Status::Pending,"../escape",text},tmp).status!=Status::Ok);
        unlink((path+"/link").c_str());unlink((path+"/demo").c_str());rmdir(tmp);
    } else std::cout<<"Root-only filesystem tests skipped (not root)\n";
    std::cout<<"Profile schema, storage, packets, live plan and acknowledgement tests passed\n";
}
