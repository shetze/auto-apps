#pragma once
#include "controller-protocol.hpp"
#include "demo-modes.hpp"
#include <string>
#include <algorithm>
#include <cmath>
#include <chrono>

// Demo-only mode request/reply, independent of resource tuning (ATC1).
namespace drive {
using Mode = demo_modes::EngineMode;
using Status = controller::Status;
constexpr std::uint32_t kMagic = 0x41544431u; // ATD1 (fixed message-type identifier)
constexpr std::size_t kBytes = 24;
constexpr std::uint32_t kMaxReverseMmS = 2778;
constexpr auto kReverseLease=std::chrono::milliseconds(600);
constexpr auto kReverseRenewal=std::chrono::milliseconds(150);
constexpr std::uint32_t kRenew = 1u, kEmergency = 2u;
struct Command {
    std::uint32_t serial = 0;
    Mode mode = Mode::Parking;
    Status status = Status::Pending;
    std::uint32_t flags = 0;
    // Only the Controller may set a nonzero reverse speed ceiling.
    std::uint32_t reverse_limit_mm_s = 0;
};
inline controller::Bytes encode(const Command &c) {
    controller::Bytes b;
    for (auto v : {kMagic,c.serial,static_cast<std::uint32_t>(c.mode),static_cast<std::uint32_t>(c.status),c.flags,c.reverse_limit_mm_s})
        controller::put(b,v);
    return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Command &c) {
    Mode mode;
    if (!p || n!=kBytes || controller::get(p)!=kMagic || !controller::get(p+4) ||
        !demo_modes::decode_mode(controller::get(p+8),mode) || controller::get(p+12)>8) return false;
    const auto flags=controller::get(p+16);
    if (flags>kEmergency || (flags==kEmergency && mode!=Mode::Parking) ||
        (flags==kRenew && mode==Mode::Parking)) return false;
    const auto limit=controller::get(p+20);
    if (limit>kMaxReverseMmS || (limit && mode!=Mode::Reverse)) return false;
    c={controller::get(p+4),mode,static_cast<Status>(controller::get(p+12)),flags,limit}; return true;
}
// Atomic Engine feedback: signed mm/s, exact standstill and emergency latch.
// A fresh sequence is required for every heartbeat, including standstill.
constexpr std::uint32_t kMotionMagic=0x41545631u; // ATV1
constexpr std::size_t kMotionBytes=36;
constexpr auto kMotionFresh=std::chrono::milliseconds(1000);
struct Motion {
    std::uint32_t sequence=0;
    Mode mode=Mode::Parking;
    std::int32_t speed_mm_s=0;
    bool stopped=true, emergency=false;
    std::int64_t position_mm=0; // signed longitudinal position in the simulated world
    std::int64_t parking_origin_mm=0; // origin of the current virtual parking scene
    bool reversing() const { return mode==Mode::Reverse || speed_mm_s<0; }
    int kmh() const { return static_cast<int>(std::lround(speed_mm_s*0.0036)); }
    std::string display_kmh() const {
        if(!stopped && std::abs(speed_mm_s)<278) {
            const int tenths=std::max(1,static_cast<int>(std::lround(std::abs(speed_mm_s)*0.036)));
            return std::string(speed_mm_s<0?"-":"")+std::to_string(tenths/10)+"."+std::to_string(tenths%10);
        }
        return std::to_string(kmh());
    }
};
inline bool newer(std::uint32_t a,std::uint32_t b) {
    return a!=b && std::uint32_t(a-b)<0x80000000u;
}
inline controller::Bytes encode_motion(const Motion &m) {
    controller::Bytes b;
    for (auto v:{kMotionMagic,m.sequence,static_cast<std::uint32_t>(m.mode),
                 static_cast<std::uint32_t>(m.speed_mm_s),(m.stopped?1u:0u)|(m.emergency?2u:0u),
                 static_cast<std::uint32_t>(static_cast<std::uint64_t>(m.position_mm)>>32),
                 static_cast<std::uint32_t>(m.position_mm),
                 static_cast<std::uint32_t>(static_cast<std::uint64_t>(m.parking_origin_mm)>>32),
                 static_cast<std::uint32_t>(m.parking_origin_mm)}) controller::put(b,v);
    return b;
}
inline bool decode_motion(const std::uint8_t *p,std::size_t n,Motion &m) {
    Mode mode;
    if (!p || n!=kMotionBytes || controller::get(p)!=kMotionMagic ||
        !controller::get(p+4) || !demo_modes::decode_mode(controller::get(p+8),mode)) return false;
    const auto raw=controller::get(p+12), flags=controller::get(p+16);
    const auto signed_speed=raw<=0x7fffffffu?std::int64_t(raw):std::int64_t(raw)-0x100000000LL;
    if (flags>3 || signed_speed < -15000 || signed_speed > 15000 ||
        (bool(flags&1u) != (signed_speed==0)) || (mode==Mode::Parking && !(flags&1u)) ||
        (mode==Mode::Reverse && signed_speed>0) ||
        ((mode==Mode::Slow || mode==Mode::Fast) && signed_speed<0) ||
        ((flags&2u) && mode!=Mode::Halt && mode!=Mode::Parking)) return false;
    const auto read_position=[](const std::uint8_t *q) {
        const auto pos=(std::uint64_t(controller::get(q))<<32)|controller::get(q+4);
        return pos<=0x7fffffffffffffffULL?static_cast<std::int64_t>(pos):-1-static_cast<std::int64_t>(~pos);
    };
    const auto signed_pos=read_position(p+20),origin=read_position(p+28);
    // Bound the demo world to +/- 1 million km, including arithmetic in Sensors.
    if (signed_pos < -1000000000000LL || signed_pos > 1000000000000LL || origin < 0 || origin > 1000000000000LL) return false;
    m={controller::get(p+4),mode,static_cast<std::int32_t>(signed_speed),bool(flags&1u),bool(flags&2u),signed_pos,origin};
    return true;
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
        cycle_.reset(); cycle_.set_parking_hold(false,now); automatic_=true; last_tick_=now;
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
    bool finish_reverse(Time now) {
        if (!automatic_ || mode()!=Mode::Reverse) return false;
        last_tick_=now; return cycle_.finish_reverse(now);
    }
    bool advance(Time now,bool settled=true) {
        if (!automatic_) return false;
        if (!settled) { cycle_.delay(now-last_tick_); last_tick_=now; return false; }
        last_tick_=now;
        const bool changed=cycle_.advance(now);
        if (cycle_.parked()) manual(Mode::Parking);
        return changed;
    }
private:
    demo_modes::ParkingCycle cycle_;
    Time last_tick_{};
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
    void select(Mode m, bool emergency=false) {
        if (active_ && desired_==m && !emergency) return;
        desired_=m; active_=true; dirty_=true; emergency_=emergency; error_.clear();
        // Emergency supersedes any outstanding request; its late reply cannot
        // match the new serial. It is not blocked by a routine renewal.
        if (emergency) pending_=false;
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
    void fail(const std::string &reason) { active_=pending_=dirty_=sent_once_=confirmed_=emergency_=false; error_=reason; }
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
        current_={serial_,desired_,Status::Pending,emergency_?kEmergency:dirty_?0u:kRenew}; out=current_; sent_=now;
        emergency_=false;
        pending_=true; dirty_=false; sent_once_=true; return true;
    }
    bool observe(const Command &answer) {
        if (!pending_||answer.serial!=current_.serial||answer.mode!=current_.mode||answer.flags!=current_.flags||answer.reverse_limit_mm_s!=current_.reverse_limit_mm_s||answer.status==Status::Pending) return false;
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
    bool active_=false,pending_=false,dirty_=false,sent_once_=false,confirmed_=false,emergency_=false;
    std::string error_;
};
} // namespace drive
