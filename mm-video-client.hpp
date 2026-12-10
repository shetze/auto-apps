#pragma once
#include "mm-video-protocol.hpp"
#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>

namespace mm_stream {
using Clock=std::chrono::steady_clock;
using Time=Clock::time_point;
// Callbacks only update a bounded, session-filtered mailbox. The ncurses
// thread alone owns selection, playback intent and rendering state.
class Inbox {
public:
    struct Update {
        std::unique_ptr<Catalog> catalog;
        std::unique_ptr<Status> status;
        std::shared_ptr<const Frame> frame;
        Time received{};
    };
    void expect(std::uint64_t session) {
        std::lock_guard<std::mutex> l(mutex_); session_=session; frame_seen_=false; status_seen_=false; update_=Update{};
    }
    void receive(Catalog value) {
        std::lock_guard<std::mutex> l(mutex_);
        if (value.session==session_) update_.catalog.reset(new Catalog(std::move(value)));
    }
    void receive(Status value) {
        std::lock_guard<std::mutex> l(mutex_);
        if (value.session!=session_ || (status_seen_ && !newer(value.serial,status_serial_))) return;
        status_seen_=true; status_serial_=value.serial; update_.status.reset(new Status(value));
    }
    void receive(Frame value,Time now) {
        std::lock_guard<std::mutex> l(mutex_);
        if (value.session!=session_ || (frame_seen_ && !newer(value.sequence,frame_sequence_))) return;
        frame_seen_=true; frame_sequence_=value.sequence;
        update_.frame=std::make_shared<Frame>(std::move(value)); update_.received=now;
    }
    Update take() {
        std::lock_guard<std::mutex> l(mutex_); Update result=std::move(update_); update_=Update{}; return result;
    }
private:
    std::mutex mutex_; std::uint64_t session_=0;
    bool frame_seen_=false,status_seen_=false; std::uint32_t frame_sequence_=0,status_serial_=0; Update update_;
};
class Player {
public:
    using Send=std::function<void(const Command&)>;
    Player(Inbox &inbox,Send send):inbox_(inbox),send_(std::move(send)) {}
    void browse() {
        stop(); entries_.clear(); selection_=0; list_pending_=true; message_="Requesting video library...";
        new_session(); request(Action::List,Clock::now()); list_serial_=serial_;
    }
    void move(int delta) {
        if (!entries_.empty()) selection_=static_cast<std::size_t>(std::max<std::int64_t>(0,
            std::min<std::int64_t>(entries_.size()-1,static_cast<std::int64_t>(selection_)+delta)));
    }
    void page(int delta) { move(delta); }
    void select(Time now) {
        if (entries_.empty() || playing_) return;
        new_session(); playing_=true; paused_=false; acknowledged_=false; stalled_=false; list_pending_=false;
        selected_name_=entries_[selection_].name; frame_.reset(); message_="Loading video on Multimedia service...";
        request(Action::Start,now,selected_name_); transition_serial_=serial_; response_at_=now; waiting_since_=now;
    }
    void stop() {
        if (playing_) request(Action::Stop,Clock::now());
        playing_=paused_=list_pending_=false; frame_.reset(); inbox_.expect(0); message_.clear();
    }
    void pause(Time now) {
        if (!playing_ || paused_) return;
        paused_=true; frame_.reset(); message_="Video paused"; request(Action::Pause,now); transition_serial_=serial_;
    }
    void resume(Time now) {
        if (!playing_ || !paused_) return;
        paused_=false; stalled_=false; frame_.reset(); message_="Waiting for fresh video frame..."; waiting_since_=now;
        request(Action::Run,now); transition_serial_=serial_;
    }
    bool poll(Time now,bool online) {
        auto u=inbox_.take(); bool changed=false;
        if (list_pending_) {
            if (u.catalog && u.catalog->serial==list_serial_) {
                list_pending_=false; entries_=std::move(u.catalog->entries); selection_=0;
                message_=u.catalog->ok ? (entries_.empty()?"No animations found":"") : "Video library unavailable (R reload)";
                changed=true;
            } else if (now-last_request_>=std::chrono::seconds(3)) {
                list_pending_=false; message_="Video library request timed out (R reload)"; changed=true;
            }
        }
        if (!playing_) return changed;
        if (!online) { fail("Multimedia service unavailable; reopen video to retry"); return true; }
        if (u.status) {
            // Old responses must not overwrite a newer local transition.
            const auto &s=*u.status;
            if (s.serial==transition_serial_ || newer(s.serial,transition_serial_)) {
                response_at_=now;
                if (s.state==State::Error || s.state==State::Idle) {
                    fail(s.state==State::Error?"Video unavailable or cannot be decoded":"Video session ended; select again"); return true;
                }
                acknowledged_=true;
                if (!paused_ && !frame_ && !stalled_ && s.state==State::Playing) {
                    const std::string waiting="Waiting for video frames...";
                    if (message_!=waiting) {message_=waiting; changed=true;}
                }
            }
        }
        if (!paused_ && u.frame && (u.frame->control_serial==transition_serial_ || newer(u.frame->control_serial,transition_serial_))) {
            frame_=std::move(u.frame); received_=u.received; message_.clear(); stalled_=false; changed=true;
        }
        if (!paused_ && frame_ && now-received_>std::chrono::milliseconds(std::max(500,2000/int(frame_->fps)))) {
            frame_.reset(); stalled_=true; message_="VIDEO STREAM STALLED - waiting for fresh frames"; changed=true;
        }
        if (!paused_ && !frame_ && !stalled_ && now-waiting_since_>=std::chrono::seconds(2)) {
            stalled_=true; message_="VIDEO STREAM STALLED - waiting for fresh frames"; changed=true;
        }
        if (now-response_at_>=std::chrono::seconds(4)) {
            fail("Video control timed out; select again"); return true;
        }
        if (now-last_request_>=std::chrono::seconds(1)) {
            // Retry initial Start until acknowledged. Run/Pause renew a
            // three-second lease; neither can recreate an expired session.
            if (!acknowledged_ && !paused_) request(Action::Start,now,selected_name_);
            else request(paused_?Action::Pause:Action::Run,now);
        }
        return changed;
    }
    int wait_ms(Time) const {return playing_?16:100;}
    bool playing() const {return playing_;}
    const std::vector<Entry>& entries() const {return entries_;}
    std::size_t selection() const {return selection_;}
    const std::string& message() const {return message_;}
    const std::string& selected_name() const {return selected_name_;}
    const Frame* frame() const {return frame_.get();}
private:
    void new_session() {
        auto stamp=static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());
        session_=std::max(session_+1,stamp); serial_=0; transition_serial_=0; inbox_.expect(session_);
    }
    void request(Action action,Time now,const std::string &name={}) {
        send_({session_,++serial_,action,name}); last_request_=now;
    }
    void fail(const std::string &message) { stop(); message_=message; }
    Inbox &inbox_; Send send_;
    std::uint64_t session_=0; std::uint32_t serial_=0,list_serial_=0,transition_serial_=0;
    bool list_pending_=false,playing_=false,paused_=false,acknowledged_=false,stalled_=false;
    std::vector<Entry> entries_; std::size_t selection_=0;
    std::string selected_name_,message_; std::shared_ptr<const Frame> frame_;
    Time last_request_{},response_at_{},received_{},waiting_since_{};
};
} // namespace mm_stream
