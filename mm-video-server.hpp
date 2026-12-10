#pragma once
#include "mm-video.hpp"
#include "mm-video-protocol.hpp"
#include <mutex>

namespace mm_stream {
// Single client, one leased stream. The control mutex protects only the small
// command state. All media decoding and canvas access belongs to the CPU worker.
class Server {
public:
    using Clock=mm_video::Player::Clock;
    using Time=Clock::time_point;
    explicit Server(std::string directory):directory_(std::move(directory)),player_(directory_) {}
    Catalog catalog(const Command &request) const;
    Status command(const Command &request, Time now);
    bool active(Time now) const;
    bool pending() const;
    // Called exclusively from the Multimedia CPU worker. If allow_frame is
    // false, only lease expiration and release of old media are processed.
    Bytes tick(Time now, bool allow_frame);
private:
    bool leased(Time now) const;
    void expire(Time now);
    std::string directory_;
    mutable std::mutex mutex_;
    std::uint64_t session_=0;
    std::uint32_t serial_=0;
    State state_=State::Idle;
    bool paused_=false;
    std::string name_;
    Time refreshed_{}, paused_since_{};
    Clock::duration paused_total_{};
    mm_video::Player player_;
    std::uint64_t loaded_session_=0;
    bool first_frame_=true;
};
} // namespace mm_stream
