#pragma once
#include "demo-presentation-actions.hpp"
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
struct Step { Ms at; std::string key; bool fixed_timeline=false; };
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
    std::vector<Step> steps; std::string line; unsigned line_no=0; bool fenced=false, demo=false; unsigned controls_version=0; std::size_t host_index=0;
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
        if ((line=="# auto-apps-controls: 2" || line=="# auto-apps-controls: 3" || line=="# auto-apps-controls: 4") && steps.empty()) { controls_version=line.back()-'0'; continue; }
        if (line[0]=='#') continue;
        if (!controls_version) return fail("missing # auto-apps-controls: 2, 3 or 4; migrate legacy driving/controller keys");
        std::istringstream row(line); std::string at,time,key,extra; Ms offset;
        if (!(row>>at>>time>>key)||at!="at"||!parse_time(time,offset)||!(key_valid(key)||(controls_version>=3&&structured_valid(key))||(controls_version==4&&v4_action(key))))
            return fail("expected: at <seconds[.mmm]> <KEY>");
        if ((row>>extra)&&extra[0]!='#') return fail("unexpected trailing token");
        if (!steps.empty()&&offset<steps.back().at) return fail("timestamps must not decrease");
        if (host_action(key)) {
            if (steps.empty() || host_index>=host_actions().size() || key!=host_actions()[host_index++])
                return fail("invalid HOST action order");
        } else if (host_index) return fail("client action after HOST handoff");
        if (steps.size()>=4096) return fail("too many steps");
        steps.push_back({offset,key,controls_version==4});
    }
    if (in.bad()||(!in.eof()&&in.fail())) return fail("read failed");
    if (markdown&&demo) return fail("unclosed auto-apps-demo fence");
    if (steps.empty()) return fail("no demo commands found");
    if (host_index && host_index!=host_actions().size()) return fail("incomplete HOST tail");
    out=std::move(steps); error.clear(); return true;
}
class Runner {
public:
    enum class State { Ready, Running, Paused, Done, Aborted };
    explicit Runner(std::vector<Step> steps, bool unattended=false):steps_(std::move(steps)), unattended_(unattended) {}
    State state() const { return state_; }
    std::size_t next() const { return index_; }
    std::size_t size() const { return steps_.size(); }
    bool active() const { return state_==State::Running; }
    const Step* peek() const { return index_<steps_.size()?&steps_[index_]:nullptr; }
    bool time_due(Time now) const { return active() && peek() && now-origin_>=peek()->at; }
    // Guided mode can be re-synchronized manually; unattended mode never
    // enters a human gate. A small overrun can consume a bounded amount of
    // chapter slack; a larger delay is an explicit failure.
    bool late(Time now) const {
        return time_due(now) && !waiting_ && !sync_action(peek()->key) &&
               now-origin_-peek()->at>std::chrono::seconds(2);
    }
    bool pause_if_late(Time now) {
        if (!late(now)) return false;
        if (!unattended_) {origin_=now-peek()->at; pause(now);}
        return true;
    }
    // A bounded late recovery shifts the next cue, never replays a burst.
    // Cap the sum within each chapter to avoid accumulating unbounded drift.
    bool recover_late(Time now) {
        if(!unattended_ || !late(now)) return false;
        auto delay=std::chrono::duration_cast<Ms>(now-origin_-peek()->at);
        if(chapter_slip_+delay>std::chrono::seconds(5)) return false;
        chapter_slip_+=delay;origin_=now-peek()->at;return true;
    }
    // A chapter boundary is an automatic re-anchor, not a PAUSE. Only
    // guided mode needs D. No late backlog is replayed across chapters.
    void chapter(Time now,Ms anchor,bool continuous=false) {
        if (!active()) return;
        if (unattended_) {
            // An external continuous track cannot wait for each render.
            // Keep the original clock unless late recovery already moved it.
            if (!continuous) origin_=now-anchor;
            chapter_slip_=Ms(0);
        }
        else pause_at(now,anchor);
    }
    bool waiting() const { return waiting_; }
    bool defer(Time now) {
        if (!time_due(now)) return true;
        if (!waiting_) {waiting_=true; wait_started_=now;}
        return now-wait_started_<=std::chrono::seconds(60);
    }
    void release(Time now) {
        if (waiting_) {if (!peek()->fixed_timeline) origin_=now-peek()->at; waiting_=false;}
    }
    // Monotonic elapsed presentation time, excluding explicit pauses. In v4
    // bounded predicate/ACK waits consume slack rather than moving all cues.
    Ms elapsed(Time now) const { return std::chrono::duration_cast<Ms>((state_==State::Paused?paused_:now)-origin_); }
    bool loaded() const { return !steps_.empty(); }
    std::string status_label() const {
        if (!loaded()) return {};
        const char *label=state_==State::Ready?"READY":state_==State::Running?(waiting_?"WAIT":"RUN"):
            state_==State::Paused?"PAUSE":state_==State::Done?"DONE":"ABORT";
        return std::string("DEMO:")+label+" "+std::to_string(index_)+"/"+std::to_string(steps_.size());
    }
    void toggle(Time now) {
        if (state_==State::Running) pause(now);
        else if (state_==State::Paused) { origin_+=now-paused_; if(waiting_) wait_started_+=now-paused_; state_=State::Running; }
        else if (!steps_.empty()) { index_=0; waiting_=false; chapter_slip_=Ms(0);origin_=now; state_=State::Running; }
    }
    void pause(Time now) { if (active()) {if(unattended_) {abort();return;} paused_=now;state_=State::Paused;} }
    // Explicit, already dispatched synchronization anchor: absorb any
    // earlier bounded delay, freeze exactly at the authored audio offset.
    void pause_at(Time now,Ms anchor) {
        if(active()) {origin_=now-anchor; pause(now);}
    }
    void abort() { state_=State::Aborted; waiting_=false; }
    bool due(Time now,std::string &key) {
        if (!time_due(now)) return false;
        const bool waited=waiting_;
        release(now);
        // A scheduling stall must not replay several stale cues in a burst.
        // Re-anchor to the next cue and require a presenter resume.
        if (!waited && !sync_action(steps_[index_].key) && now-origin_-steps_[index_].at>std::chrono::seconds(2)) {
            if(!unattended_) {origin_=now-steps_[index_].at; pause(now);}
            return false;
        }
        key=steps_[index_++].key;
        // Caller acknowledges last key by calling finish() after dispatch.
        return true;
    }
    // A named authentication chapter immediately follows its VIEW/TUNE at
    // the same offset. Consume it before displaying the PIN dialog (if any),
    // so guided mode pauses once, never twice. Unattended mode re-anchors
    // after the actual authentication result.
    bool consume_auth_sync(Time now,Ms anchor,const std::string &name) {
        if(!active() || !peek() || !peek()->fixed_timeline || peek()->at!=anchor ||
           peek()->key!="SYNC:"+name || !time_due(now)) return false;
        std::string key;
        if(!due(now,key)) return false;
        if(!unattended_) pause_at(now,anchor);
        return true;
    }
    bool finish() { if (active()&&index_==steps_.size()) {state_=State::Done;return true;} return false; }
private:
    std::vector<Step> steps_;
    State state_=State::Ready;
    std::size_t index_=0;
    Time origin_{},paused_{},wait_started_{};
    bool waiting_=false;
    bool unattended_=false;
    Ms chapter_slip_{0};
};
} // namespace demo_runner
