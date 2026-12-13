#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>

// Pure (no SOME/IP, no UI) rules for the five engine phases, CPU demo
// duty cycle and the automatic radio-volume changes.
namespace demo_modes {

// Keep existing wire values; Halt is a distinct, transient stop.
enum class EngineMode : std::uint32_t { Slow = 0, Reverse = 1, Fast = 2, Parking = 3, Halt = 4 };

inline bool decode_mode(std::uint32_t raw, EngineMode &mode) {
    if (raw > static_cast<std::uint32_t>(EngineMode::Halt)) return false;
    mode = static_cast<EngineMode>(raw); return true;
}
inline const char *name(EngineMode mode) {
    switch (mode) {
    case EngineMode::Slow: return "Slow";
    case EngineMode::Reverse: return "Reverse";
    case EngineMode::Fast: return "Fast";
    case EngineMode::Parking: return "Parking";
    case EngineMode::Halt: return "Halt";
    }
    return "Unknown";
}
struct Phase { EngineMode mode; std::chrono::seconds duration; };
constexpr std::chrono::seconds kCycleDuration{60};
constexpr std::size_t kPhaseCount = 5;
inline Phase phase(std::size_t index, bool departing = true) {
    using S = std::chrono::seconds;
    if (departing) {
        switch (index % 5) {
        case 0: return {EngineMode::Reverse, S(10)};
        case 1: return {EngineMode::Slow, S(15)};
        case 2: return {EngineMode::Fast, S(15)};
        case 3: return {EngineMode::Slow, S(15)};
        default: return {EngineMode::Halt, S(5)};
        }
    }
    switch (index % 4) {
    case 0: return {EngineMode::Slow, S(10)};
    case 1: return {EngineMode::Fast, S(35)};
    case 2: return {EngineMode::Slow, S(10)};
    default: return {EngineMode::Halt, S(5)};
    }
}

// A stop request is latched until the next Halt.
// A departure from Parking always starts the initial reversing cycle;
// traffic-light cycles never reverse. Deadlines are monotonic and anchored.
class ParkingCycle {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    ParkingCycle() { reset(); }
    void reset() {
        phase_index_ = 0; departing_ = true; hold_requested_ = held_ = true;
        deadline_ = Time::max(); ++generation_;
    }
    bool advance(Time now) {
        if (held_) return false;
        bool changed = false;
        while (now >= deadline_) {
            ++phase_index_; ++generation_; changed = true;
            if (phase_index_ == (departing_ ? 5u : 4u)) {
                departing_ = false; phase_index_ = 0;
                // Skip complete traffic-light cycles after long suspension.
                if (!hold_requested_ && now - deadline_ >= kCycleDuration)
                    deadline_ += kCycleDuration * ((now - deadline_) / kCycleDuration);
            }
            if (mode() == EngineMode::Halt && hold_requested_) {
                park(); break;
            }
            deadline_ += phase(phase_index_, departing_).duration;
        }
        return changed;
    }
    // An acknowledged parking-assist stop completes the departure's reverse phase.
    bool finish_reverse(Time now) {
        if (held_ || !departing_ || phase_index_!=0) return false;
        deadline_=now; return advance(now);
    }
    bool set_parking_hold(bool requested, Time now) {
        if (requested == hold_requested_) return false;
        hold_requested_ = requested;
        if (!requested && held_) {
            held_ = false; departing_ = true; phase_index_ = 0;
            deadline_ = now + phase(0).duration; ++generation_;
        } else if (requested && mode() == EngineMode::Halt) {
            park(); ++generation_;
        }
        return true;
    }
    EngineMode mode() const { return held_ ? EngineMode::Parking : phase(phase_index_, departing_).mode; }
    std::size_t phase_index() const { return phase_index_; }
    Time deadline() const { return deadline_; }
    void delay(Clock::duration elapsed) { if (!held_ && elapsed>Clock::duration::zero()) deadline_+=elapsed; }
    bool parking_hold_requested() const { return hold_requested_; }
    bool parked() const { return held_; }
    std::uint64_t generation() const { return generation_; }
private:
    void park() { held_ = true; deadline_ = Time::max(); }
    std::size_t phase_index_ = 0;
    Time deadline_{};
    bool departing_ = true, hold_requested_ = false, held_ = false;
    std::uint64_t generation_ = 0;
};

// Keep one common wall-clock period for half/full load. Halving the number
// of busy milliseconds without pacing would still saturate a CPU core.
inline std::chrono::microseconds cpu_budget(unsigned peak_ms, bool full) {
    return std::chrono::microseconds(static_cast<std::int64_t>(peak_ms) *
                                     (full ? 1000 : 500));
}
inline std::chrono::milliseconds cpu_period(unsigned configured_ms) {
    return std::chrono::milliseconds(configured_ms);
}

class VolumePolicy {
public:
    explicit VolumePolicy(unsigned starting_volume = 50)
        : base_(std::min(100u, starting_volume)) {}

    void set_mode(EngineMode mode) {
        if (mode == mode_)
            return;
        mode_ = mode;
        // Reverse temporarily lowers the radio. The base volume remains
        // intact unless the user manually adjusts it during Reverse.
        reverse_auto_ = mode == EngineMode::Reverse;
    }

    unsigned change(int delta) {
        if (reverse_auto_) {
            base_ = 30;
            reverse_auto_ = false;
        }
        const int adjusted = static_cast<int>(base_) + delta;
        base_ = static_cast<unsigned>(std::max(0, std::min(100, adjusted)));
        return current();
    }

    unsigned current() const {
        if (reverse_auto_)
            return 30;
        return std::min(100u, base_ + (mode_ == EngineMode::Fast ? 10u : 0u));
    }
    unsigned base() const { return base_; }
    EngineMode mode() const { return mode_; }

private:
    unsigned base_;
    EngineMode mode_ = EngineMode::Slow;
    bool reverse_auto_ = false;
};

// Video is allowed only outside Fast, and camera is allowed only in Reverse.
inline bool fast_warning(EngineMode mode, bool video_view_open) {
    return mode == EngineMode::Fast && video_view_open;
}
inline bool media_load(bool local_video_playing, bool camera_frame_visible,
                       EngineMode mode) {
    return mode != EngineMode::Fast && (local_video_playing || camera_frame_visible);
}

} // namespace demo_modes
