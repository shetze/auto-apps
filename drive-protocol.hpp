#pragma once
#include "controller-protocol.hpp"
#include "demo-modes.hpp"
#include <string>

// Demo-only mode request/reply, independent of resource tuning (ATC1).
namespace drive {
using Mode = demo_modes::EngineMode;
using Status = controller::Status;
constexpr std::uint32_t kMagic = 0x41544431u; // ATD1
constexpr std::size_t kBytes = 16;
struct Command {
    std::uint32_t serial = 0;
    Mode mode = Mode::Parking;
    Status status = Status::Pending;
};
inline controller::Bytes encode(const Command &c) {
    controller::Bytes b;
    for (auto v : {kMagic,c.serial,static_cast<std::uint32_t>(c.mode),static_cast<std::uint32_t>(c.status)})
        controller::put(b,v);
    return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Command &c) {
    Mode mode;
    if (!p || n!=kBytes || controller::get(p)!=kMagic || !controller::get(p+4) ||
        !demo_modes::decode_mode(controller::get(p+8),mode) || controller::get(p+12)>8) return false;
    c={controller::get(p+4),mode,static_cast<Status>(controller::get(p+12))}; return true;
}
// A lost UI, Controller or routing session must not leave the simulated car
// moving indefinitely. This is a demonstration lease, not a safety mechanism.
class Lease {
public:
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    bool apply(Mode m,Time now) {
        until_=m==Mode::Parking?Time::max():now+std::chrono::seconds(5);
        const bool changed=m!=mode_; mode_=m; return changed;
    }
    bool expire(Time now) { return now>=until_ && apply(Mode::Parking,now); }
    Mode mode() const { return mode_; }
    Time deadline() const { return until_; }
private:
    Mode mode_=Mode::Parking;
    Time until_=Time::max();
};
// Manual mode cancels the autonomous cycle. S retains the old departure /
// next-Halt stop behavior; when manually driving, S parks immediately.
class Journey {
public:
    using Time=Lease::Time;
    Mode mode() const { return automatic_?cycle_.mode():manual_; }
    bool automatic() const { return automatic_; }
    bool stopping() const { return automatic_ && cycle_.parking_hold_requested() && !cycle_.parked(); }
    void manual(Mode m) { automatic_=false; manual_=m; cycle_.reset(); }
    void toggle(Time now) {
        if (mode()==Mode::Parking) {
            cycle_.reset(); cycle_.set_parking_hold(false,now); automatic_=true;
        } else if (automatic_) {
            cycle_.set_parking_hold(true,now);
            if (cycle_.parked()) manual(Mode::Parking);
        } else manual(Mode::Parking);
    }
    bool advance(Time now) {
        if (!automatic_) return false;
        const bool changed=cycle_.advance(now);
        if (cycle_.parked()) manual(Mode::Parking);
        return changed;
    }
private:
    demo_modes::ParkingCycle cycle_;
    Mode manual_=Mode::Parking;
    bool automatic_=false;
};
// UI-owned command/renewal state. Acknowledgements never manufacture a
// vehicle mode field; display continues to consume Engine telemetry.
class Session {
public:
    using Time=Lease::Time;
    explicit Session(std::uint32_t seed):serial_(seed) {}
    void select(Mode m) { desired_=m; active_=true; dirty_=true; error_.clear(); }
    void fail(const std::string &reason) { active_=pending_=dirty_=sent_once_=false; error_=reason; }
    bool active() const { return active_; }
    bool pending() const { return pending_; }
    bool expired(Time now) const { return active_ && sent_once_ && now-sent_>=std::chrono::seconds(4); }
    void clear_error() { error_.clear(); }
    const std::string &error() const { return error_; }
    bool tick(Time now,bool ready,Command &out) {
        if (!active_) return false;
        if (!ready) { fail("OFFLINE"); return false; }
        if (pending_) {
            if (now-sent_>=std::chrono::seconds(4)) fail("TIMEOUT");
            return false;
        }
        if (!dirty_ && (desired_==Mode::Parking || now-sent_<std::chrono::seconds(1))) return false;
        if (++serial_==0) ++serial_;
        current_={serial_,desired_,Status::Pending}; out=current_; sent_=now;
        pending_=true; dirty_=false; sent_once_=true; return true;
    }
    bool observe(const Command &answer) {
        if (!pending_||answer.serial!=current_.serial||answer.mode!=current_.mode||answer.status==Status::Pending) return false;
        pending_=false;
        if (answer.status!=Status::Ok) fail(controller::status_name(answer.status));
        else if (!dirty_&&desired_==Mode::Parking) {active_=false; sent_once_=false;}
        return true;
    }
private:
    std::uint32_t serial_;
    Mode desired_=Mode::Parking;
    Command current_;
    Time sent_{};
    bool active_=false,pending_=false,dirty_=false,sent_once_=false;
    std::string error_;
};
} // namespace drive
