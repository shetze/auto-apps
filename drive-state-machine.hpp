#pragma once
#include "drive-protocol.hpp"

namespace drive {
// Controller owns the authorized journey transition, independently of tuning.
// The requested mode is not the applied mode. Only fresh atomic Engine
// feedback can establish standstill. Renewal cannot establish new intent.
class Guardian {
public:
    using Time=Lease::Time;
    struct Action { Mode mode=Mode::Parking; bool emergency=false; };
    bool fresh(Time now) const { return seen_ && confirmed_ && now-at_<=kMotionFresh; }
    bool observe(const Motion &m,Time now) {
        if (seen_ && !newer(m.sequence,motion_.sequence)) return false;
        confirmed_=seen_ && now-at_<=kMotionFresh;
        motion_=m; at_=now; seen_=true;
        if (m.emergency) {
            trip();
            // Do not downgrade an emergency until the Engine itself confirms
            // the emergency latch AND physical standstill.
            if (m.mode==Mode::Parking && m.stopped) emergency_required_=false;
        }
        return true;
    }
    void disconnect() { trip(); seen_=confirmed_=false; }
    void trip(bool force=false) {
        emergency_required_=emergency_required_ || force || active_ ||
            (seen_ && (!motion_.stopped || motion_.mode!=Mode::Parking));
        desired_=Mode::Parking; active_=false; fault_=true;
    }
    Status request(const Command &c,Time now) {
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
        if (active_ && desired_!=from && c.mode!=desired_ && c.mode!=Mode::Halt) return Status::Denied;
        desired_=c.mode; active_=true; fault_=false; until_=now+std::chrono::seconds(3);
        return Status::Ok;
    }
    Action tick(Time now) {
        if (!fresh(now) || (active_ && now>=until_)) trip();
        if (fault_) return {Mode::Parking,emergency_required_ || !fresh(now) || motion_.mode!=Mode::Parking || !motion_.stopped};
        if (desired_==Mode::Parking) return {motion_.stopped?Mode::Parking:Mode::Halt,false};
        // Both actual direction and mode matter; require Halt/standstill before
        // applying an opposite direction, including zero speed before departure.
        if ((desired_==Mode::Reverse && (motion_.speed_mm_s>0 || (!motion_.stopped && motion_.speed_mm_s==0) ||
                                        motion_.mode==Mode::Slow || motion_.mode==Mode::Fast)) ||
            ((desired_==Mode::Slow||desired_==Mode::Fast) && motion_.reversing()) ||
            (motion_.mode==Mode::Halt && !motion_.stopped && desired_!=Mode::Halt))
            return {Mode::Halt,false};
        return {desired_,false};
    }
    const Motion &motion() const { return motion_; }
    bool fault() const { return fault_; }
private:
    Motion motion_;
    Time at_{},until_{};
    Mode desired_=Mode::Parking;
    bool seen_=false,confirmed_=false,active_=false,fault_=true,emergency_required_=false;
};
} // namespace drive
