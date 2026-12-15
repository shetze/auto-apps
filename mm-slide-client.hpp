#pragma once
#include "mm-slide-protocol.hpp"
#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
namespace mm_slide {
using Clock=std::chrono::steady_clock;using Time=Clock::time_point;
struct Update {std::shared_ptr<const mm_stream::Frame> frame;std::string error;};
class Inbox {
public:
    void expect(std::uint64_t token){std::lock_guard<std::mutex> l(mutex_);token_=token;update_={};}
    void receive(mm_stream::Frame frame){std::lock_guard<std::mutex> l(mutex_);if(frame.session==token_&&!update_.frame&&update_.error.empty())update_.frame=std::make_shared<mm_stream::Frame>(std::move(frame));}
    void receive(Failure failure){std::lock_guard<std::mutex> l(mutex_);if(failure.token==token_&&!update_.frame&&update_.error.empty())update_.error=error_name(failure.error);}
    Update take(){std::lock_guard<std::mutex> l(mutex_);auto u=std::move(update_);update_={};return u;}
private:std::mutex mutex_;std::uint64_t token_=0;Update update_;
};
// One in-flight static frame request, one prefetched frame, one displayed
// frame. Unlike a video stream, a confirmed slide has no stall/lease timer.
class Client {
public:
    using Send=std::function<void(const Request&)>;
    Client(Inbox &inbox,Send send):inbox_(inbox),send_(std::move(send)){}
    void clear(){visible_=false;display_.reset();shown_={};}
    void reset(){clear();pending_=false;prefetch_={};cache_.reset();cached_={};error_.clear();inbox_.expect(0);}
    bool busy()const{return pending_;} bool visible()const{return visible_;} bool loading()const{return visible_&&!display_;}
    const std::string &name()const{return shown_.id;}
    const mm_stream::Frame *frame()const{return display_.get();}
    const std::string &error()const{return error_;}
    bool request(Request r,bool prefetch,Time now){
        if(!prefetch){visible_=true;shown_=r;display_.reset();error_.clear();if(cache_&&same(cached_,r)){display_=std::move(cache_);cached_={};return true;}
            if(pending_&&same(prefetch_,r)){show_pending_=true;return true;}}
        if(pending_)return false;
        if(prefetch){cache_.reset();cached_={};}
        r.token=std::max(token_+1,std::uint64_t(now.time_since_epoch().count()));token_=r.token;prefetch_=r;show_pending_=!prefetch;pending_=true;sent_=now;inbox_.expect(token_);send_(r);return true;
    }
    bool poll(Time now,bool online){
        if(!online&&(visible_||pending_||cache_)){reset();error_="slide provider disconnected";return true;}
        if(!pending_)return false;auto u=inbox_.take();
        if(!u.frame&&u.error.empty()&&now-sent_<std::chrono::seconds(8))return false;
        pending_=false;inbox_.expect(0);
        if(!u.frame){if(show_pending_&&visible_&&same(shown_,prefetch_)){error_=u.error.empty()?"slide request timed out":u.error;display_.reset();}return true;}
        if(show_pending_&&visible_&&same(shown_,prefetch_))display_=std::move(u.frame);
        else if(!show_pending_){cache_=std::move(u.frame);cached_=prefetch_;}
        return true;
    }
private:
    Inbox &inbox_;Send send_;std::uint64_t token_=0;bool pending_=false,show_pending_=false,visible_=false;
    Request shown_,prefetch_,cached_;std::shared_ptr<const mm_stream::Frame> display_,cache_;std::string error_;Time sent_{};
};
} // namespace mm_slide
