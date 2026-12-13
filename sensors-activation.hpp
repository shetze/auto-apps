#pragma once

#include "sensors-protocol.hpp"
#include "parking-protocol.hpp"

namespace sensors {

// Camera activation follows actual motion and rear clearance; hold the view
// across standstill and forward departure. Fault invalidates old frames.
class Activation {
public:
    void engine_availability(bool online) {
        if (engine_online_ == online)
            return;
        engine_online_ = online;
        update(CameraState::Fault);
    }

    void engine_motion(const drive::Motion &m) {
        if (!engine_online_) return;
        const auto d=parking::distance(m);
        if (m.reversing() || (m.stopped && d<=parking::kReleaseMm)) engaged_=true;
        if (m.speed_mm_s>0 && d>=parking::kCameraOffMm) engaged_=false;
        update(engaged_?CameraState::Active:CameraState::Inactive);
    }
    void stale() { update(CameraState::Fault); }

    CameraState state() const { return state_; }
    bool active() const { return state_ == CameraState::Active; }
    std::uint32_t epoch() const { return epoch_; }

private:
    void update(CameraState next) {
        if (next != state_) {
            state_ = next;
            ++epoch_;
        }
    }
    bool engine_online_ = false, engaged_ = false;
    CameraState state_ = CameraState::Fault;
    std::uint32_t epoch_ = 0;
};

} // namespace sensors
