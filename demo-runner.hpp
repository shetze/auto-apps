#pragma once
#include <chrono>
#include <cstdint>
#include <istream>
#include <sstream>
#include <string>
#include <vector>
#include <utility>

namespace demo_runner {
using Clock=std::chrono::steady_clock;
using Time=Clock::time_point;
using Ms=std::chrono::milliseconds;
struct Step { Ms at; std::string key; };
inline bool key_valid(const std::string &key) {
    if (key.size()==1) {
        const char c=key[0];
        // Runner controls are physical-only; never allow Q (exit).
        if (c=='a'||c=='A'||c=='d'||c=='D') return false;
        return (c>='a'&&c<='z'&&c!='q')||(c>='A'&&c<='Z'&&c!='Q')||
               (c>='0'&&c<='9')||c=='+'||c=='-'||c=='_';
    }
    return key=="SPACE"||key=="ENTER"||key=="ESC"||key=="UP"||key=="DOWN"||key=="LEFT"||key=="RIGHT"||
           key=="PAGEUP"||key=="PAGEDOWN"||key=="BACKSPACE";
}
inline bool valid_name(const std::string &name) {
    if (name.empty()||name.size()>128||name.front()=='.'||name.find("..")!=std::string::npos) return false;
    for (char c:name) if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.')) return false;
    return (name.size()>5&&name.substr(name.size()-5)==".demo")||
           (name.size()>3&&name.substr(name.size()-3)==".md");
}
// Absolute seconds (or seconds.mmm), bounded to 24 h. No floating point,
// shell execution, relative delays or locale dependence.
inline bool parse_time(const std::string &s,Ms &out) {
    if (s.empty()||s.size()>10) return false;
    std::uint64_t whole=0, frac=0, digits=0; bool dot=false, seen=false;
    for (char c:s) {
        if (c=='.'&&!dot&&seen) { dot=true; continue; }
        if (c<'0'||c>'9') return false;
        if (dot) { if (++digits>3) return false; frac=frac*10+(c-'0'); }
        else { seen=true; whole=whole*10+(c-'0'); if (whole>86400) return false; }
    }
    if (!seen||(dot&&!digits)) return false;
    while (digits<3) { frac*=10; ++digits; }
    if (whole==86400&&frac) return false;
    out=Ms(whole*1000+frac); return true;
}
inline bool parse(std::istream &in,bool markdown,std::vector<Step> &out,std::string &error) {
    std::vector<Step> steps; std::string line; unsigned line_no=0; bool fenced=false, demo=false, controls_v2=false;
    auto fail=[&](const std::string &why){error="line "+std::to_string(line_no)+": "+why;return false;};
    while (std::getline(in,line)) {
        ++line_no;
        if (line_no>50000||line.size()>8192) return fail("script too large");
        auto start=line.find_first_not_of(" \t\r");
        if (start==std::string::npos) continue;
        auto end=line.find_last_not_of(" \t\r"); line=line.substr(start,end-start+1);
        if (markdown && line.compare(0,3,"```")==0) {
            if (!fenced) {fenced=true;demo=line=="```auto-apps-demo";}
            else if (line=="```") {fenced=false;demo=false;}
            else if (demo) return fail("unexpected fence");
            continue;
        }
        if (markdown&&!demo) continue;
        if (line=="# auto-apps-controls: 2" && steps.empty()) { controls_v2=true; continue; }
        if (line[0]=='#') continue;
        if (!controls_v2) return fail("missing # auto-apps-controls: 2; migrate legacy driving/controller keys");
        std::istringstream row(line); std::string at,time,key,extra; Ms offset;
        if (!(row>>at>>time>>key)||at!="at"||!parse_time(time,offset)||!key_valid(key))
            return fail("expected: at <seconds[.mmm]> <KEY>");
        if ((row>>extra)&&extra[0]!='#') return fail("unexpected trailing token");
        if (!steps.empty()&&offset<steps.back().at) return fail("timestamps must not decrease");
        if (steps.size()>=4096) return fail("too many steps");
        steps.push_back({offset,key});
    }
    if (in.bad()||(!in.eof()&&in.fail())) return fail("read failed");
    if (markdown&&demo) return fail("unclosed auto-apps-demo fence");
    if (steps.empty()) return fail("no demo commands found");
    out=std::move(steps); error.clear(); return true;
}
class Runner {
public:
    enum class State { Ready, Running, Paused, Done, Aborted };
    explicit Runner(std::vector<Step> steps):steps_(std::move(steps)) {}
    State state() const { return state_; }
    std::size_t next() const { return index_; }
    std::size_t size() const { return steps_.size(); }
    bool active() const { return state_==State::Running; }
    bool loaded() const { return !steps_.empty(); }
    std::string status_label() const {
        if (!loaded()) return {};
        const char *label=state_==State::Ready?"READY":state_==State::Running?"RUN":
            state_==State::Paused?"PAUSE":state_==State::Done?"DONE":"ABORT";
        return std::string("DEMO:")+label+" "+std::to_string(index_)+"/"+std::to_string(steps_.size());
    }
    void toggle(Time now) {
        if (state_==State::Running) pause(now);
        else if (state_==State::Paused) { origin_+=now-paused_; state_=State::Running; }
        else if (!steps_.empty()) { index_=0; origin_=now; state_=State::Running; }
    }
    void pause(Time now) { if (active()) {paused_=now;state_=State::Paused;} }
    void abort() { state_=State::Aborted; }
    bool due(Time now,std::string &key) {
        if (!active()||index_>=steps_.size()||now-origin_<steps_[index_].at) return false;
        // A scheduling stall must not replay several stale cues in a burst.
        // Re-anchor to the next cue and require a presenter resume.
        if (now-origin_-steps_[index_].at>std::chrono::seconds(2)) {
            origin_=now-steps_[index_].at; pause(now); return false;
        }
        key=steps_[index_++].key;
        // Caller acknowledges last key by calling finish() after dispatch.
        return true;
    }
    bool finish() { if (active()&&index_==steps_.size()) {state_=State::Done;return true;} return false; }
private:
    std::vector<Step> steps_;
    State state_=State::Ready;
    std::size_t index_=0;
    Time origin_{},paused_{};
};
} // namespace demo_runner
