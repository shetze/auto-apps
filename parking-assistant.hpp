#pragma once
#include "parking-protocol.hpp"
#include <deque>

namespace parking {
// Demo-only longitudinal assist. The camera is not in the control loop.
class Assistant {
public:
    using Time=drive::Lease::Time;
    void disconnect() { ranges_.clear(); history_.clear(); } // retain the stop latch
    void sensor_lost() { ranges_.clear(); }
    void motion(const drive::Motion &m,Time now) {
        history_.push_back({m,now});
        while(history_.size()>8) history_.pop_front();
    }
    bool observe(const Range &r,Time now) {
        if(!ranges_.empty() && !drive::newer(r.motion_sequence,ranges_.back().r.motion_sequence)) return false;
        // Either callback may arrive first. Retain the previous matched range
        // until the new range has matching ATV1 feedback.
        ranges_.push_back({r,now}); while(ranges_.size()>8) ranges_.pop_front(); return true;
    }
    bool fresh(Time now) const {
        return matched(now)!=nullptr;
    }
    std::int64_t clearance(const drive::Motion &m,Time now) const {
        const auto *r=matched(now);
        return r?std::int64_t(r->distance_mm)+m.position_mm-r->position_mm:0;
    }
    bool blocked() const { return blocked_; }
    State state() const { return state_; }
    // Budget 1.2 s for the 0.6 s observation age plus the 0.6 s reverse lease.
    // Reserve 400 mm; this is a simulation assumption, not a timing proof.
    // v*t + v^2/(2*a) <= available distance, a=2.5 m/s^2.
    static std::uint32_t speed_limit(std::int64_t mm) {
        const double d=std::max(0.0,(mm-kMinMm)/1000.0);
        constexpr double a=2.5,t=1.2;
        double v=std::sqrt(a*a*t*t+2*a*d)-a*t;
        if(mm<=1000) v=std::min(v,2.0/3.6);
        // Round down in 50 mm/s increments to avoid unnecessary commands.
        return v*1000>=drive::kMaxReverseMmS?drive::kMaxReverseMmS:static_cast<std::uint32_t>(std::max(0.0,std::floor(v*20)*50));
    }
    struct Decision { bool stop=false, emergency=false; std::uint32_t limit=0; };
    Decision tick(drive::Mode desired,const drive::Motion &m,Time now) {
        const bool reversing=desired==drive::Mode::Reverse || m.reversing();
        if(!fresh(now)) {
            state_=State::Fault;
            return {reversing,reversing,0};
        }
        const auto d=clearance(m,now);
        if(m.mode==drive::Mode::Reverse || m.speed_mm_s<0) engaged_=true;
        if(reversing && d<=kStopMm) { blocked_=engaged_=true; }
        // Releasing the latch requires actual forward movement, not a mode bit.
        if(blocked_ && m.speed_mm_s>0 && d>=kReleaseMm) blocked_=false;
        if(engaged_ && m.speed_mm_s>0 && d>=kCameraOffMm) engaged_=false;
        if(reversing) {
            const auto v=std::max(0.0,-m.speed_mm_s/1000.0);
            // Immediate emergency if even nominal service braking with a
            // short command latency would consume the remaining clearance.
            if(v>0 && v*0.15+v*v/5.0>std::max(0.0,(d-kMinMm)/1000.0)) {
                blocked_=engaged_=true; state_=State::Blocked; return {true,true,0};
            }
        }
        if(desired==drive::Mode::Reverse) {
            if(blocked_) {state_=State::Blocked; return {true,false,0};}
            auto cap=speed_limit(d);
            if(!cap) {blocked_=engaged_=true;state_=State::Blocked;return {true,false,0};}
            engaged_=true; state_=cap<drive::kMaxReverseMmS?State::Limiting:State::Approach;
            return {false,false,cap};
        }
        if(blocked_) state_=State::Blocked;
        else if(engaged_) state_=m.speed_mm_s>0?State::Clearing:State::Approach;
        else state_=State::Inactive;
        return {};
    }
    bool admit_reverse(const drive::Motion &m,Time now) {
        if(!fresh(now)) {state_=State::Fault;return false;}
        if(clearance(m,now)<=kStopMm) {blocked_=engaged_=true;state_=State::Blocked;}
        return !blocked_;
    }
private:
    struct Observation { drive::Motion m; Time at; };
    std::deque<Observation> history_;
    struct RangeObservation { Range r; Time at; };
    std::deque<RangeObservation> ranges_;
    const Range *matched(Time now) const {
        for(auto it=ranges_.rbegin();it!=ranges_.rend();++it) {
            if(now-it->at>kFresh) continue;
            for(const auto &h:history_) if(h.m.sequence==it->r.motion_sequence && now-h.at<=kFresh) {
                if(h.m.position_mm!=it->r.position_mm) return nullptr;
                if(h.m.parking_origin_mm!=history_.back().m.parking_origin_mm) continue;
                return &it->r;
            }
        }
        return nullptr;
    }
    bool blocked_=false,engaged_=false;
    State state_=State::Inactive;
};
} // namespace parking
