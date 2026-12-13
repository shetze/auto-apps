#pragma once
#include "drive-protocol.hpp"
#include "parking-assistant.hpp"

namespace drive {
// Controller owns the authorized journey transition, independently of tuning.
// The requested mode is not the applied mode. Only fresh atomic Engine
// feedback can establish standstill. Renewal cannot establish new intent.
class Guardian {
public:
    using Time=Lease::Time;
    struct Action { Mode mode=Mode::Parking; bool emergency=false; std::uint32_t reverse_limit_mm_s=0; };
    bool fresh(Time now) const { return seen_ && confirmed_ && now-at_<=kMotionFresh; }
    bool observe(const Motion &m,Time now) {
        if (seen_ && !newer(m.sequence,motion_.sequence)) return false;
        confirmed_=seen_ && now-at_<=kMotionFresh;
        motion_=m; at_=now; seen_=true; assistant_.motion(m,now);
        if (m.emergency) {
            trip();
            // Do not downgrade an emergency until the Engine itself confirms
            // the emergency latch AND physical standstill.
            if (m.mode==Mode::Parking && m.stopped) emergency_required_=false;
        }
        return true;
    }
    void disconnect() { trip(); seen_=confirmed_=false; assistant_.disconnect(); }
    void sensor_lost() { assistant_.sensor_lost(); }
    bool observe_range(const parking::Range &r,Time now) { return assistant_.observe(r,now); }
    parking::State parking_state() const { return assistant_.state(); }
    void trip(bool force=false) {
        emergency_required_=emergency_required_ || force || active_ ||
            (seen_ && (!motion_.stopped || motion_.mode!=Mode::Parking));
        desired_=Mode::Parking; active_=false; fault_=true;
    }
    Status request(const Command &c,Time now) {
        if(c.reverse_limit_mm_s) return Status::Invalid; // never trust a QM speed ceiling
        // Park/emergency always override pending motion, even on stale feedback.
        if (c.mode==Mode::Parking) {
            if (c.flags==kEmergency) trip(true);
            else if (!fresh(now) || fault_ || motion_.emergency) trip();
            else { desired_=Mode::Parking; active_=false; fault_=false; }
            return Status::Ok;
        }
        if (!fresh(now)) { trip(); return Status::Unavailable; }
        if (active_ && now>=until_) trip();
        if (c.flags==kRenew) {
            if (!active_ || fault_ || c.mode!=desired_) return Status::Denied;
            until_=now+std::chrono::seconds(3); return Status::Ok;
        }
        // A restart/fault does not authorize continuation of the old lease.
        if (emergency_required_ || ((!active_ || fault_) && !(motion_.mode==Mode::Parking && motion_.stopped && !motion_.emergency))) return Status::Denied;
        const auto from=motion_.mode;
        // No Fast/Slow -> Reverse jump; no Reverse -> Fast or Park -> Fast.
        // Reverse -> Slow is the automatic departure request, mediated via Halt.
        if ((c.mode==Mode::Reverse && (from==Mode::Slow||from==Mode::Fast)) ||
            (c.mode==Mode::Fast && from!=Mode::Slow && from!=Mode::Fast)) return Status::Invalid;
        // A new motion request cannot bypass an unfinished mediated transition.
        if (active_ && desired_!=from && c.mode!=desired_ && c.mode!=Mode::Halt &&
            !(assistant_.blocked() && from==Mode::Halt && motion_.stopped && c.mode==Mode::Slow)) return Status::Denied;
        if(c.mode==Mode::Reverse && !assistant_.admit_reverse(motion_,now))
            return assistant_.blocked()?Status::Denied:Status::Unavailable;
        desired_=c.mode; active_=true; fault_=false; until_=now+std::chrono::seconds(3);
        return Status::Ok;
    }
    Action tick(Time now) {
        if (!fresh(now) || (active_ && now>=until_)) trip();
        const auto assist=assistant_.tick(desired_,motion_,now);
        if (assist.emergency) trip(true);
        if (fault_) return {Mode::Parking,emergency_required_ || !fresh(now) || motion_.mode!=Mode::Parking || !motion_.stopped};
        if (assist.stop && desired_==Mode::Reverse) return {Mode::Halt,false};
        if (desired_==Mode::Parking) return {motion_.stopped?Mode::Parking:Mode::Halt,false};
        // Both actual direction and mode matter; require Halt/standstill before
        // applying an opposite direction, including zero speed before departure.
        if ((desired_==Mode::Reverse && (motion_.speed_mm_s>0 || (!motion_.stopped && motion_.speed_mm_s==0) ||
                                        motion_.mode==Mode::Slow || motion_.mode==Mode::Fast)) ||
            ((desired_==Mode::Slow||desired_==Mode::Fast) && motion_.reversing()) ||
            (motion_.mode==Mode::Halt && !motion_.stopped && desired_!=Mode::Halt))
            return {Mode::Halt,false};
        return {desired_,false,desired_==Mode::Reverse?assist.limit:0u};
    }
    const Motion &motion() const { return motion_; }
    bool fault() const { return fault_; }
private:
    Motion motion_;
    parking::Assistant assistant_;
    Time at_{},until_{};
    Mode desired_=Mode::Parking;
    bool seen_=false,confirmed_=false,active_=false,fault_=true,emergency_required_=false;
};
} // namespace drive
