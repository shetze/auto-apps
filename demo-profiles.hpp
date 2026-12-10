#pragma once
// Numeric, versioned demo configuration. Never shell-source profile files.
// All profile consumers use the same schema and bounds as the tuning protocol.
#include "controller-protocol.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <sys/stat.h>
#include <cstdint>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace demo_profiles {
constexpr const char *kDirectory = "/etc/auto-apps";
constexpr const char *kDefaults = "/etc/auto-apps/defaults";
constexpr const char *kActive = "/run/auto-apps-config/defaults";
constexpr std::size_t kMaxFile = 4096, kMaxPacket = 8192, kMaxProfiles = 64;
using controller::Target;
using controller::Knob;
using controller::Status;
inline unsigned index(Target t) { return static_cast<unsigned>(t); }
inline unsigned count(unsigned t) { return controller::knob_count(t); }
inline const char *target_key(unsigned t) {
    static const char *keys[] = {"qm", "engine", "multimedia", "sensors"};
    return keys[t];
}
inline const char *knob_key(unsigned k) {
    static const char *keys[] = {"memory_max", "cpu_weight", "affinity", "cpu_ms", "ram_mib", "mutex", "rt_priority", "shared_mutex"};
    return keys[k];
}
inline bool valid_name(const std::string &name) {
    if (name.empty() || name.size() > 48 || name == "qm-partition") return false;
    auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
    if (!alnum(name.front())) return false;
    for (char c : name) if (!alnum(c) && c != '_' && c != '-') return false;
    return true;
}
struct Config {
    std::array<std::array<std::uint32_t,8>,4> values{};
    unsigned engine_period=100, engine_deadline=100, multimedia_period=100, multimedia_deadline=100;
    unsigned camera_width=100, camera_height=30, camera_fps=10, poll_seconds=15, tuning_enabled=1, auto_load_enabled=0, engine_allow_rt=1;
    Config() {
        values[0]={{40,0,0,0,0,0,0}};
        values[1]={{0,100,2,80,10,0,0}};
        values[2]={{0,100,2,25,256,0,0}};
        values[3]={{0,100,0,0,0,0,0}};
    }
    std::uint32_t get(Target t, Knob k) const { return values[index(t)][controller::index(k)]; }
    unsigned period(Target t) const { return t == Target::Engine ? engine_period : t == Target::Multimedia ? multimedia_period : 300; }
    unsigned deadline(Target t) const { return t == Target::Engine ? engine_deadline : multimedia_deadline; }
    bool valid() const {
        if (engine_period<5 || engine_period>2000 || !engine_deadline || engine_deadline>engine_period ||
            multimedia_period<5 || multimedia_period>2000 || !multimedia_deadline || multimedia_deadline>multimedia_period ||
            camera_width<100 || camera_width>240 || camera_height<30 || camera_height>80 || !camera_fps || camera_fps>30 ||
            poll_seconds<5 || poll_seconds>300 || tuning_enabled>1 || auto_load_enabled>1 || engine_allow_rt>1) return false;
        for (unsigned t=0;t<4;++t) for (unsigned k=0;k<count(t);++k) {
            controller::Command c{0,static_cast<Target>(t),controller::knob_at(k),values[t][k],Status::Pending};
            if (!controller::valid(c)) return false;
        }
        if (values[1][3]>engine_period || values[2][3]>multimedia_period ||
            (values[1][6] && !engine_allow_rt) || values[2][6] || values[3][6]) return false;
        // QM contains Multimedia. Zero denotes inheritance.
        if (values[0][2] && values[2][2] && (values[2][2]&~values[0][2])) return false;
        return true;
    }
    bool same_startup(const Config &b) const {
        return engine_period==b.engine_period && engine_deadline==b.engine_deadline &&
            multimedia_period==b.multimedia_period && multimedia_deadline==b.multimedia_deadline &&
            camera_width==b.camera_width && camera_height==b.camera_height && camera_fps==b.camera_fps &&
            poll_seconds==b.poll_seconds && tuning_enabled==b.tuning_enabled && engine_allow_rt==b.engine_allow_rt;
    }
};
// Schema order is also the canonical serialization order.
inline std::vector<std::pair<std::string,std::uint32_t*>> fields(Config &c) {
    std::vector<std::pair<std::string,std::uint32_t*>> result;
    for (unsigned t=0;t<4;++t) for (unsigned k=0;k<count(t);++k)
        result.emplace_back(std::string(target_key(t))+"."+knob_key(k), &c.values[t][k]);
    result.insert(result.end(), {{"engine.period_ms",&c.engine_period},{"engine.deadline_ms",&c.engine_deadline},
        {"multimedia.period_ms",&c.multimedia_period},{"multimedia.deadline_ms",&c.multimedia_deadline},
        {"sensors.camera_width",&c.camera_width},{"sensors.camera_height",&c.camera_height},
        {"sensors.camera_fps",&c.camera_fps},{"controller.poll_seconds",&c.poll_seconds},
        {"controller.tuning_enabled",&c.tuning_enabled},{"controller.auto_load_enabled",&c.auto_load_enabled},{"engine.allow_rt",&c.engine_allow_rt}});
    return result;
}
inline std::string serialize(Config c) {
    std::ostringstream out; out << "version=3\n";
    for (auto &f : fields(c)) out << f.first << '=' << *f.second << '\n';
    return out.str();
}
inline bool number(const std::string &s, std::uint32_t &out) {
    if (s.empty() || s.size()>10) return false;
    std::uint64_t n=0;
    for(char c:s) { if(c<'0'||c>'9') return false; n=n*10+unsigned(c-'0'); if(n>0xffffffffu) return false; }
    out=static_cast<std::uint32_t>(n); return true;
}
inline bool parse(const std::string &text, Config &out) {
    if (text.empty() || text.size()>kMaxFile) return false;
    Config c; std::map<std::string,std::uint32_t*> expected;
    std::uint32_t version=0; expected.emplace("version",&version);
    for(auto &f:fields(c)) expected.emplace(f.first,f.second);
    std::istringstream in(text); std::string line;
    while(std::getline(in,line)) {
        if(line.empty() || line.front()=='#') continue;
        auto eq=line.find('='); if(eq==std::string::npos) return false;
        auto i=expected.find(line.substr(0,eq));
        if(i==expected.end() || !number(line.substr(eq+1),*i->second)) return false;
        expected.erase(i);
    }
    // Older profiles migrate newly introduced switches to OFF.
    if(version==1) {
        if(expected.erase("controller.auto_load_enabled")!=1) return false;
    }
    if(version==1 || version==2) {
        if(expected.erase("engine.shared_mutex")!=1 || expected.erase("multimedia.shared_mutex")!=1) return false;
    } else if(version!=3) return false;
    if(!expected.empty() || !c.valid()) return false;
    out=c; return true;
}
inline bool read(const std::string &path, Config &out) {
    std::ifstream in(path,std::ios::binary);
    if (!in) return false;
    std::string s; char b[512];
    while(in.read(b,sizeof b) || in.gcount()) {
        s.append(b,static_cast<std::size_t>(in.gcount())); if(s.size()>kMaxFile) return false;
    }
    return !in.bad() && parse(s,out);
}
// Application containers see a read-only boot snapshot. Standalone apps use
// their local defaults file; a malformed/missing profile is a startup error.
inline const Config &active() {
    static const Config c=[] {
        Config result;
        struct stat st{};
        const char *path=kActive;
        if (::stat("/run/auto-apps-config", &st) != 0 && errno == ENOENT) path=kDefaults;
        if(!read(path,result)) throw std::runtime_error(std::string("Invalid demo profile: ")+path);
        return result;
    }();
    return c;
}
inline bool snapshot_values(const controller::Snapshot &s, Config &c) {
    if(s.last.status==Status::Pending || s.auto_pending || s.auto_enabled>1) return false;
    Config copy=c;
    copy.auto_load_enabled=s.auto_enabled;
    for(unsigned t=0;t<4;++t) {
        const auto &n=s.nodes[t];
        if(!n.available || n.age_ms>(t==0?310000u:4000u)) return false;
        for(unsigned k=0;k<count(t);++k) {
            if(n.statuses[k]!=Status::Ok || n.values[k]==0xffffffffu) return false;
            copy.values[t][k]=(k==1 && n.values[k]==0xfffffffeu)?100u:n.values[k];
        }
    }
    if(!copy.valid()) return false;
    c=copy; return true;
}
// One additional bounded, type-tagged request/reply protocol. Names cannot be
// paths. Save payload is a canonical numeric profile, never executable text.
enum class Operation : std::uint32_t { List=1, Load=2, Save=3 };
struct Packet {
    std::uint32_t serial=0;
    Operation op=Operation::List;
    Status status=Status::Pending;
    std::string name, data;
};
constexpr std::uint32_t kMagic=0x41545031u; // ATP1
inline controller::Bytes encode(const Packet &p) {
    controller::Bytes b;
    for(auto n:{kMagic,p.serial,static_cast<std::uint32_t>(p.op),static_cast<std::uint32_t>(p.status),
                 static_cast<std::uint32_t>(p.name.size()),static_cast<std::uint32_t>(p.data.size())}) controller::put(b,n);
    b.insert(b.end(),p.name.begin(),p.name.end()); b.insert(b.end(),p.data.begin(),p.data.end()); return b;
}
inline bool decode(const std::uint8_t *raw,std::size_t size,Packet &p) {
    if(!raw||size<24||size>=kMaxPacket||controller::get(raw)!=kMagic) return false;
    auto op=controller::get(raw+8), status=controller::get(raw+12), n=controller::get(raw+16), d=controller::get(raw+20);
    if(op<1||op>3||status>8||n>48||d>kMaxFile||24ull+n+d!=size) return false;
    Packet v{controller::get(raw+4),static_cast<Operation>(op),static_cast<Status>(status),
        std::string(reinterpret_cast<const char*>(raw+24),n),std::string(reinterpret_cast<const char*>(raw+24+n),d)};
    if(!v.serial || (v.op==Operation::List ? !v.name.empty() : !valid_name(v.name))) return false;
    p=std::move(v); return true;
}
inline bool list_names(const std::string &text,std::vector<std::string> &out) {
    std::istringstream in(text); std::string name; std::vector<std::string> names;
    while(std::getline(in,name)) {
        if(!valid_name(name)||names.size()>=kMaxProfiles||std::find(names.begin(),names.end(),name)!=names.end()) return false;
        names.push_back(name);
    }
    out=std::move(names); return true;
}
// Validate the full plan before issuing the first command. Temporarily expand
// the outer cpuset only when needed to accommodate the desired child mask.
inline bool plan(const Config &desired,const Config &running,const controller::Snapshot &s,
                 std::vector<controller::Command> &out) {
    if(!desired.valid() || !desired.same_startup(running)) return false;
    Config before=running; if(!snapshot_values(s,before)) return false;
    const auto parent=s.nodes[0].parent_mask;
    if(!parent || parent==0xffffffffu) return false;
    const auto final_qm=desired.values[0][2]?desired.values[0][2]:parent;
    const auto final_mm=desired.values[2][2]?desired.values[2][2]:final_qm;
    if((final_qm&~parent)||(final_mm&~final_qm)) return false;
    for(unsigned t:{1u,3u}) if(desired.values[t][2] && (desired.values[t][2]&~s.nodes[t].parent_mask)) return false;
    std::vector<controller::Command> commands;
    auto add=[&](unsigned t,unsigned k,std::uint32_t v) {
        commands.push_back({0,static_cast<Target>(t),controller::knob_at(k),v,Status::Pending});
    };
    // Suspend automatic CPU writes during the sequential live profile load.
    // Enable only after the new Multimedia baseline is acknowledged. If
    // loading fails partway, the existing partial-apply semantics apply.
    if(before.auto_load_enabled) commands.push_back({0,Target::Controller,Knob::AutoLoad,0,Status::Pending});
    // Do not temporarily lower the QM memory ceiling before adjusting its child.
    const auto current_qm=before.values[0][2];
    if((final_mm&~current_qm)!=0) add(0,2,current_qm|final_qm);
    for(unsigned t:{1u,2u,3u}) for(unsigned k=0;k<count(t);++k) {
        // Always SET multimedia CPU on load so its automatic baseline is reset.
        if(desired.values[t][k]!=before.values[t][k] || (t==2&&k==3)) add(t,k,desired.values[t][k]);
    }
    for(unsigned k=0;k<3;++k) if(desired.values[0][k]!=before.values[0][k] || (k==2&&(final_mm&~current_qm)))
        add(0,k,desired.values[0][k]);
    if(desired.auto_load_enabled) commands.push_back({0,Target::Controller,Knob::AutoLoad,1,Status::Pending});
    out=std::move(commands); return true;
}
} // namespace demo_profiles
