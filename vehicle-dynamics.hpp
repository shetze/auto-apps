#pragma once
#include "drive-protocol.hpp"
#include <algorithm>
#include <cmath>

namespace drive {
// Illustrative flat-road model. Net rates are limited; traction compensates
// rolling resistance at the target. No instantaneous speed assignments at
// mode changes, no overshoot or sign change under braking.
struct VehicleConfig {
    double mass_kg=1500.0;
    double acceleration=1.5, service_brake=2.5, emergency_brake=5.0;
    double rolling_coefficient=0.015, air_drag=0.4; // N/(m/s)^2
};
class Vehicle {
public:
    using Time=Lease::Time;
    explicit Vehicle(Time start, VehicleConfig config={}):config_(config),at_(start) {}
    Mode mode() const { return mode_; }
    double speed() const { return v_; }
    double position() const { return position_; }
    bool stopped() const { return v_==0.0; }
    bool emergency() const { return emergency_; }
    Motion motion(std::uint32_t sequence) const {
        auto speed=static_cast<std::int32_t>(std::lround(v_*1000));
        if (!speed && !stopped()) speed=v_<0?-1:1;
        return {sequence,mode_,speed,stopped(),emergency_,static_cast<std::int64_t>(std::llround(position_*1000)),static_cast<std::int64_t>(std::llround(parking_origin_*1000))};
    }
    bool reversing() const { return mode_==Mode::Reverse || v_<0; }
    // Update on monotonic wall time; if a lease expired during a delayed
    // wakeup, integrate up to its deadline, then brake for the remainder.
    void advance(Time now) {
        if (now<=at_) return;
        if (deadline_!=Time::max() && now>=deadline_) {
            integrate(std::chrono::duration<double>(deadline_-at_).count());
            at_=deadline_; brake(true);
        }
        integrate(std::chrono::duration<double>(now-at_).count()); at_=now;
    }
    Status apply(Mode requested, std::uint32_t flags, Time now, std::uint32_t reverse_limit_mm_s=0) {
        advance(now);
        if (reverse_limit_mm_s>kMaxReverseMmS || (reverse_limit_mm_s && requested!=Mode::Reverse)) return Status::Invalid;
        if (flags==kEmergency) { brake(true); return Status::Ok; }
        if (requested==Mode::Parking) {
            if (stopped()) { enter_parking(); park_after_=false; emergency_=false; deadline_=Time::max(); }
            else if (!emergency_) brake(false);
            return Status::Ok;
        }
        // Local actuator interlock is defense in depth, not journey policy.
        if (emergency_) return Status::Denied; // explicit Park at standstill must clear latch
        if (flags==kRenew && requested!=mode_) return Status::Denied;
        if ((requested==Mode::Reverse && v_>0) || (forward(requested) && v_<0)) return Status::Denied;
        reverse_limit_=reverse_limit_mm_s;
        mode_=requested; emergency_=false; park_after_=false;
        deadline_=now+(requested==Mode::Reverse && reverse_limit_mm_s?kReverseLease:std::chrono::milliseconds(5000)); return Status::Ok;
    }
    static bool forward(Mode m) { return m==Mode::Slow || m==Mode::Fast; }
    static double target(Mode m) {
        switch(m) {
        case Mode::Reverse: return -10.0/3.6;
        case Mode::Slow: return 20.0/3.6;
        case Mode::Fast: return 50.0/3.6;
        default: return 0;
        }
    }
private:
    void brake(bool emergency) {
        emergency_=emergency; park_after_=true; deadline_=Time::max();
        if(stopped()) enter_parking(); else mode_=Mode::Halt;
    }
    void integrate(double seconds) {
        // Integrate distance as well as velocity. Once the target is reached,
        // the remainder is constant-speed motion (bounded computation).
        const double goal=mode_==Mode::Reverse && reverse_limit_?
            std::max(target(mode_),-static_cast<double>(reverse_limit_)/1000.0):target(mode_);
        while(seconds>0 && v_!=goal) {
            const double dt=std::min(seconds,0.02); seconds-=dt;
            const double direction=goal>v_?1.0:-1.0;
            const bool slowing=v_!=0 && direction*v_<0;
            const double resistance=config_.rolling_coefficient*9.81+
                config_.air_drag*v_*v_/config_.mass_kg;
            // Brake/traction forces in N; configured values specify maximum
            // actuator acceleration, with passive resistance superimposed.
            const double force=config_.mass_kg*(slowing?
                (emergency_?config_.emergency_brake:config_.service_brake):config_.acceleration);
            const double net=force/config_.mass_kg+(slowing?resistance:-resistance);
            const double step=std::max(0.0,net)*dt;
            if (step==0) { position_+=v_*(seconds+dt); seconds=0; break; }
            const double before=v_;
            const double changing=std::min(dt,std::abs(goal-v_)/net);
            v_+=direction*std::min(std::abs(goal-v_),step);
            if(std::abs(goal-v_)<1e-10) v_=goal;
            position_+=(before+v_)*0.5*changing+v_*(dt-changing);
        }
        position_+=v_*seconds;
        if (park_after_ && stopped()) { enter_parking(); park_after_=false; }
    }
    // New scene only at confirmed Park after a substantial forward excursion.
    // This pose marker allows Sensors to reconstruct the same obstacle after
    // its own restart, including during a reverse manoeuvre.
    void enter_parking() {
        if(mode_!=Mode::Parking && position_>=parking_origin_+5.0) parking_origin_=position_;
        mode_=Mode::Parking;
    }
    VehicleConfig config_;
    Time at_, deadline_=Time::max();
    Mode mode_=Mode::Parking;
    double v_=0,position_=0,parking_origin_=0;
    std::uint32_t reverse_limit_=0;
    bool emergency_=false,park_after_=false;
};
} // namespace drive
