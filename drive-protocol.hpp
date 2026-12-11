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
// Manual driving is a signed speed ladder. Parking is a separate state;
// it can depart forwards or backwards, and reversing direction crosses Halt.
inline Mode step_mode(Mode mode, bool faster) {
    switch (mode) {
    case Mode::Parking: return faster ? Mode::Slow : Mode::Reverse;
    case Mode::Reverse: return faster ? Mode::Halt : Mode::Reverse;
    case Mode::Halt: return faster ? Mode::Slow : Mode::Reverse;
    case Mode::Slow: return faster ? Mode::Fast : Mode::Halt;
    case Mode::Fast: return faster ? Mode::Fast : Mode::Slow;
    }
    return mode;
}
// Three consecutive lowercase s presses within 750 ms, or uppercase S.
// Time is monotonic. Unrelated physical input clears the sequence.
class StopGesture {
public:
    using Time=Lease::Time;
    void clear() { count_=0; }
    bool press(bool emergency, Time now) {
        if (emergency) { clear(); return true; }
        if (!count_ || now-first_>std::chrono::milliseconds(750)) {
            first_=now; count_=1; return false;
        }
        if (++count_==3) { clear(); return true; }
        return false;
    }
private:
    unsigned count_=0;
    Time first_{};
};
// Manual mode cancels the autonomous cycle. Lowercase s requests a normal
// stop; only the emergency gesture bypasses the cycle and resets counters.
class Journey {
public:
    using Time=Lease::Time;
    Mode mode() const { return automatic_?cycle_.mode():manual_; }
    bool automatic() const { return automatic_; }
    bool stopping() const { return automatic_ && cycle_.parking_hold_requested() && !cycle_.parked(); }
    void manual(Mode m) { automatic_=false; manual_=m; cycle_.reset(); }
    bool start(Time now) {
        if (automatic_ || mode()!=Mode::Parking) return false;
        cycle_.reset(); cycle_.set_parking_hold(false,now); automatic_=true;
        return true;
    }
    void stop(Time now) {
        if (automatic_) {
            cycle_.set_parking_hold(true,now);
            if (cycle_.parked()) manual(Mode::Parking);
        } else if (mode()!=Mode::Parking) {
            manual(mode()==Mode::Halt ? Mode::Parking : Mode::Halt);
        }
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
inline const char *journey_label(const Journey &journey,bool demo_running) {
    if (demo_running) return "DEMO";
    if (journey.stopping()) return "STOP REQ";
    if (journey.automatic()) return "AUTO";
    return "WAIT";
}
// UI-owned command/renewal state. Acknowledgements never manufacture a
// vehicle mode field; display continues to consume Engine telemetry.
class Session {
public:
    using Time=Lease::Time;
    explicit Session(std::uint32_t seed):serial_(seed) {}
    void select(Mode m) {
        if (active_ && desired_==m) return;
        desired_=m; active_=true; dirty_=true; error_.clear();
    }
    // Do not mistake routine lease renewals for a change of mode.
    bool changing() const {
        return active_ && (dirty_ || (pending_ && (!confirmed_ || current_.mode!=acknowledged_)));
    }
    bool awaiting_telemetry(Mode actual) const {
        return changing() || (confirmed_ && desired_!=actual);
    }
    bool ack_late(Time now) const { return pending_ && now-sent_>=std::chrono::milliseconds(500); }
    bool parking_requested() const { return active_ && desired_==Mode::Parking; }
    void fail(const std::string &reason) { active_=pending_=dirty_=sent_once_=confirmed_=false; error_=reason; }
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
        if (answer.status!=Status::Ok) {
            // A queued emergency Park must not be discarded just because the
            // preceding motion/renewal failed. Try Park once on the free slot.
            if (!(dirty_ && desired_==Mode::Parking && current_.mode!=Mode::Parking))
                fail(controller::status_name(answer.status));
        } else {
            confirmed_=true; acknowledged_=answer.mode;
            if (!dirty_&&desired_==Mode::Parking) {active_=false; sent_once_=false;}
        }
        return true;
    }
private:
    std::uint32_t serial_;
    Mode desired_=Mode::Parking, acknowledged_=Mode::Parking;
    Command current_;
    Time sent_{};
    bool active_=false,pending_=false,dirty_=false,sent_once_=false,confirmed_=false;
    std::string error_;
};
} // namespace drive
