#pragma once
#include "demo-profiles.hpp"
#include "drive-protocol.hpp"
#include "mm-slide-protocol.hpp"
#include <string>
#include <vector>

namespace demo_runner {
// Structured cues use bounded, typed values. There is deliberately no command
// interpreter, arbitrary pathname, PIN or privileged host operation here.
inline bool host_action(const std::string &key) { return key.rfind("HOST:",0)==0; }
inline const std::vector<std::string>& host_actions() {
    static const std::vector<std::string> keys={"HOST:ROOT", "HOST:QM", "HOST:DRIVE", "HOST:STOP_QM", "HOST:JOURNAL"};
    return keys;
}
inline bool tune_action(const std::string &key, controller::Command &cmd) {
    if(key.rfind("SET:",0)!=0) return false;
    auto t=key.find(':',4), k=t==std::string::npos?t:key.find(':',t+1);
    if(t==std::string::npos||k==std::string::npos) return false;
    auto target=key.substr(4,t-4), knob=key.substr(t+1,k-t-1);
    using T=controller::Target; using K=controller::Knob;
    if(target=="QM") cmd.target=T::Qm;
    else if(target=="ENGINE") cmd.target=T::Engine;
    else if(target=="MULTIMEDIA") cmd.target=T::Multimedia;
    else if(target=="SENSORS") cmd.target=T::Sensors;
    else if(target=="CONTROLLER") cmd.target=T::Controller;
    else return false;
    if(knob=="CPU_WEIGHT") cmd.knob=K::CpuWeight;
    else if(knob=="AFFINITY") cmd.knob=K::Affinity;
    else if(knob=="CPU_MS") cmd.knob=K::DemoCpu;
    else if(knob=="SHARED_MUTEX") cmd.knob=K::SharedMutex;
    else if(knob=="AUTO_LOAD") cmd.knob=K::AutoLoad;
    else return false;
    cmd.status=controller::Status::Pending;
    return demo_profiles::number(key.substr(k+1),cmd.value)&&controller::valid(cmd);
}
inline bool profile_action(const std::string &key, demo_profiles::Operation &op, std::string &name) {
    if(key.rfind("SAVE:",0)==0) op=demo_profiles::Operation::Save;
    else if(key.rfind("LOAD:",0)==0) op=demo_profiles::Operation::Load;
    else return false;
    name=key.substr(5);
    return demo_profiles::valid_name(name) && !(op==demo_profiles::Operation::Save && name=="defaults");
}
inline bool drive_action(const std::string &key,drive::Mode &mode) {
    if(key=="DRIVE:PARK") mode=drive::Mode::Parking;
    else if(key=="DRIVE:HALT") mode=drive::Mode::Halt;
    else if(key=="DRIVE:SLOW") mode=drive::Mode::Slow;
    else if(key=="DRIVE:FAST") mode=drive::Mode::Fast;
    else if(key=="DRIVE:REVERSE") mode=drive::Mode::Reverse;
    else return false;
    return true;
}
inline bool drive_allowed(drive::Mode actual,drive::Mode desired,bool emergency,bool assist_stop) {
    using M=drive::Mode;
    if((emergency&&desired!=M::Parking)||(assist_stop&&desired==M::Reverse)) return false;
    return desired==actual || (desired==M::Halt&&actual!=M::Parking) ||
        (desired==M::Parking&&actual==M::Halt) ||
        (desired!=M::Parking&&desired!=M::Halt&&
         (desired==drive::step_mode(actual,true)||desired==drive::step_mode(actual,false)));
}
// Version 4 adds presentation-only, bounded actions. Keep v2/v3 semantics.
inline bool background_tune(const std::string &key, controller::Command &cmd) {
    return key.rfind("BG:",0)==0 && tune_action(key.substr(3),cmd);
}
inline bool slide_action(const std::string &key) {
    mm_slide::Request r;bool prefetch=false;return mm_slide::action(key,r,prefetch);
}
inline bool hold_action(const std::string &key, std::uint32_t &seconds) {
    return key.rfind("HOLD:",0)==0 && demo_profiles::number(key.substr(5),seconds) && seconds>=1 && seconds<=45;
}
struct MeasurementCue {unsigned cell=0,duration_ms=0;std::string label;};
inline bool measure_action(const std::string &key, MeasurementCue &out) {
    if(key.rfind("MEASURE:",0)!=0)return false;
    auto a=key.find(':',8), b=a==std::string::npos?a:key.find(':',a+1);
    if(a!=9||b==std::string::npos||key[8]<'0'||key[8]>'9')return false;
    std::uint32_t seconds; if(!demo_profiles::number(key.substr(a+1,b-a-1),seconds)||seconds<2||seconds>300)return false;
    auto label=key.substr(b+1);for(char &c:label)if(c=='_')c=' ';
    if(!measurement::label_ok(label)||label.find(':')!=std::string::npos)return false;
    out={unsigned(key[8]-'0'),seconds*1000,label};return true;
}
inline bool measurement_wait(const std::string &key, unsigned &slot) {
    if(key.size()!=14 || key.rfind("WAIT:MEASURE:",0)!=0 || key.back()<'0' || key.back()>'9') return false;
    slot=static_cast<unsigned>(key.back()-'0');return true;
}
// Named, non-executable synchronization anchors. A bounded identifier is
// deliberately not a free-form instruction or a command to the host.
inline bool sync_action(const std::string &key) {
    if(key=="SYNC") return true;
    if(key.rfind("SYNC:",0)!=0 || key.size()<6 || key.size()>29) return false;
    for(char c:key.substr(5)) if(!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_')) return false;
    return true;
}
inline bool tuning_tour(const std::string &key, std::uint32_t &seconds) {
    return key.rfind("TOUR:TUNING:",0)==0 && demo_profiles::number(key.substr(12),seconds)
        && seconds>=1 && seconds<=45;
}
inline bool v4_action(const std::string &key) {
    controller::Command cmd; std::uint32_t seconds; unsigned slot; MeasurementCue cue;
    return tuning_tour(key,seconds)||key=="FOCUS:MULTIMEDIA:CPU_MS"||
        background_tune(key,cmd)||slide_action(key)||hold_action(key,seconds)||measure_action(key,cue)||
        measurement_wait(key,slot)||sync_action(key);
}
inline bool structured_valid(const std::string &key) {
    static const std::vector<std::string> allowed={
        "VIEW:RADIO","VIEW:MONITOR","VIEW:VIDEO","VIEW:RESOURCE","VIEW:CPU","VIEW:MUTEX",
        "DRIVE:PARK","DRIVE:HALT","DRIVE:SLOW","DRIVE:FAST","DRIVE:REVERSE",
        "WAIT:READY","WAIT:PARK","WAIT:HALT","WAIT:SLOW","WAIT:FAST","WAIT:REVERSE",
        "WAIT:PA_STOP","WAIT:CAMERA","WAIT:CAMERA_CLEAR","WAIT:VIDEO_CATALOG","WAIT:VIDEO_FRAME",
        "CHECK:FACTORY","TUNE","RESET","RADIO:ON","VOLUME:60","WAIT:VOLUME_60","WAIT:VOLUME_30"};
    controller::Command cmd; demo_profiles::Operation op; std::string name;
    return std::find(allowed.begin(),allowed.end(),key)!=allowed.end() ||
        std::find(host_actions().begin(),host_actions().end(),key)!=host_actions().end() ||
        tune_action(key,cmd)||profile_action(key,op,name);
}
} // namespace demo_runner
