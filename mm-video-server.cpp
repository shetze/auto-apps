#include "mm-video-server.hpp"
#include <caca.h>
#include <iostream>
#include <exception>
#include <stdexcept>

namespace mm_stream {
Catalog Server::catalog(const Command &r) const {
    Catalog reply{r.session,r.serial,true,{}};
    std::string error;
    const auto entries=mm_video::discover(directory_,error);
    if (!error.empty() && entries.empty() && error.find("No .caca,")!=0) reply.ok=false;
    for (const auto &e:entries) if (valid_name(e.name)) reply.entries.push_back({e.name,e.directory});
    if (encode(reply).empty()) { reply.ok=false; reply.entries.clear(); }
    return reply;
}
bool Server::leased(Time now) const {
    return (state_==State::Loading || state_==State::Playing || state_==State::Paused) &&
           now-refreshed_<std::chrono::seconds(3);
}
void Server::expire(Time now) {
    if ((state_==State::Loading || state_==State::Playing || state_==State::Paused) && !leased(now))
        state_=State::Idle;
}
Status Server::command(const Command &r,Time now) {
    std::lock_guard<std::mutex> lock(mutex_);
    expire(now);
    if (!valid_command(r) || r.action==Action::List) return {r.session,r.serial,State::Error};
    // Session IDs are monotonic steady-clock values from the same host. Never
    // allow a delayed start/renew to resurrect a stopped or expired stream.
    if (r.action==Action::Start && r.session>session_) {
        session_=r.session; serial_=r.serial; name_=r.name; paused_=false;
        state_=State::Loading; refreshed_=now; paused_total_=Clock::duration::zero();
    } else if (r.action==Action::Stop && r.session>session_) {
        session_=r.session; serial_=r.serial; state_=State::Idle;
    } else if (r.session==session_) {
        if (newer(r.serial,serial_)) {
            serial_=r.serial;
            if (r.action==Action::Stop) state_=State::Idle;
            else if (leased(now)) {
                if (r.action==Action::Start && r.name!=name_) return {r.session,r.serial,State::Error};
                if (r.action==Action::Pause && !paused_) { paused_=true; paused_since_=now; }
                else if (r.action==Action::Run && paused_) { paused_=false; paused_total_+=now-paused_since_; }
                if (state_!=State::Loading) state_=paused_?State::Paused:State::Playing;
                refreshed_=now;
            }
        }
    } else return {r.session,r.serial,State::Idle};
    return {r.session,r.serial,state_};
}
bool Server::active(Time now) const {
    std::lock_guard<std::mutex> lock(mutex_); return leased(now) && !paused_;
}
bool Server::pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !paused_ && (state_==State::Loading || state_==State::Playing);
}
Bytes Server::tick(Time now,bool allow_frame) {
    std::uint64_t session; bool paused; std::string name;
    std::uint32_t serial; Time media_now;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        expire(now);
        session=leased(now)?session_:0; paused=paused_; name=name_;
        serial=serial_; media_now=now-paused_total_;
    }
    if (loaded_session_!=session) { player_.stop(); loaded_session_=0; first_frame_=true; }
    if (!session) return {};
    if (paused) return {};
    if (!allow_frame) return {};
    try {
        if (!loaded_session_) {
            if (!player_.select_name(name,media_now)) {
                std::cerr<<"VIDEO: "<<player_.message()<<std::endl;
                std::lock_guard<std::mutex> lock(mutex_);
                if(session_==session && leased(Clock::now())) state_=State::Error;
                return {};
            }
            // File loading itself may take a long time. Anchor playback only
            // after loading completes, not before the blocking filesystem IO.
            now=Clock::now();
            // Account for pause requests received during file loading. Even
            // if the worker did not run during Pause/Run, the clock excludes
            // that interval. Start the timeline at the actual load completion.
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (session_!=session || !leased(now)) {player_.stop();return {};}
                serial=serial_; paused=paused_;
                media_now=(paused?paused_since_:now)-paused_total_;
            }
            player_.restart_clock(media_now);
            loaded_session_=session;
            first_frame_=true;
            if (paused) return {};
        }
        const bool due=player_.advance(media_now);
        if (!first_frame_ && !due) return {};
        first_frame_=false;
        const auto &source=player_.current_frame();
        if (caca_set_frame(source.canvas.get(),source.index)!=0) throw std::runtime_error("invalid canvas frame");
        Frame f; f.session=session; f.sequence=player_.sequence(); f.control_serial=serial; f.width=source.width; f.height=source.height;
        f.max_width=player_.animation()->width(); f.max_height=player_.animation()->height(); f.fps=player_.animation()->fps();
        f.cells.reserve(std::size_t(f.width)*f.height);
        for (int y=0;y<source.height;++y) for (int x=0;x<source.width;++x) {
            auto cp=caca_get_char(source.canvas.get(),x,y);
            if (cp==CACA_MAGIC_FULLWIDTH) cp=0;
            else if (!valid_glyph(cp) || cp==0) cp=32;
            const auto attr=caca_get_attr(source.canvas.get(),x,y);
            auto fg=caca_attr_to_ansi_fg(attr), bg=caca_attr_to_ansi_bg(attr);
            f.cells.push_back({cp,static_cast<std::uint8_t>(fg<=17?fg:16),static_cast<std::uint8_t>(bg<=17?bg:16)});
        }
        auto bytes=encode(f);
        if (bytes.empty()) throw std::runtime_error("video frame exceeds wire bounds");
        std::lock_guard<std::mutex> lock(mutex_);
        if (session_!=session || !leased(Clock::now()) || paused_) return {};
        state_=State::Playing;
        return bytes;
    } catch (const std::exception &e) {
        std::cerr<<"VIDEO: "<<e.what()<<std::endl;
        std::lock_guard<std::mutex> lock(mutex_);
        if(session_==session && leased(Clock::now())) state_=State::Error;
        player_.stop(); loaded_session_=0;
        return {};
    }
}
} // namespace mm_stream
