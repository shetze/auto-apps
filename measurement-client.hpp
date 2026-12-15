#pragma once
#include "controller-measurement-protocol.hpp"
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
namespace measurement {
// Client-side orchestration state only. The result records are never retained
// by the client: only slot/generation/state are copied from responses.
using ClientClock=std::chrono::steady_clock;using ClientTime=ClientClock::time_point;
class Inbox {
public:
    void expect(std::uint64_t t){std::lock_guard<std::mutex> l(mutex_);token_=t;reply_.reset();}
    void receive(Reply r){std::lock_guard<std::mutex> l(mutex_);if(token_==r.token&&!reply_)reply_.reset(new Reply(std::move(r)));}
    std::unique_ptr<Reply> take(){std::lock_guard<std::mutex> l(mutex_);return std::move(reply_);}
private:std::mutex mutex_;std::uint64_t token_=0;std::unique_ptr<Reply> reply_;
};
class Client {
public:
    using Send=std::function<void(const Request&)>;
    Client(Inbox &inbox,Send send):inbox_(inbox),send_(std::move(send)){}
    bool active()const{return slot_<kCells;}
    bool complete(unsigned cell)const{return cell<kCells&&ids_[cell]&&states_[cell]==State::Valid;}
    unsigned slot()const{return slot_;}
    const std::string &error()const{return error_;}
    void reset(){slot_=kCells;pending_=false;ids_={};states_={};error_.clear();inbox_.expect(0);}
    bool start(unsigned cell,unsigned ms,const std::string &label,ClientTime now){
        if(active()||pending_||cell>=kCells)return false;Request q{1,Operation::Start,ms,label,{{cell,0}}};if(!valid(q))return false;
        slot_=cell;ids_[cell]=0;states_[cell]=State::Recording;error_.clear();deadline_=now+std::chrono::milliseconds(ms+12000);send(q,now);return true;
    }
    // Explicit cancellation is best effort. Process death alone never sends
    // ABORT: the Root Controller owns the interval and completed cells.
    void cancel(ClientTime now){if(active()&&ids_[slot_]){Request q{next(now),Operation::Abort,0,"",{{slot_,ids_[slot_]}}};send_(q);}slot_=kCells;pending_=false;inbox_.expect(0);}
    bool bind(std::vector<Ref> &refs)const{for(auto &ref:refs){if(ref.cell>=kCells||(!complete(ref.cell)&&states_[ref.cell]!=State::Empty))return false;ref.generation=ids_[ref.cell];}return true;}
    enum class Tick{Idle,Running,Complete,Invalid};
    Tick poll(ClientTime now,bool online){
        if(!active())return Tick::Idle;
        if(!online||now>=deadline_)return fail("measurement transport or deadline expired");
        if(pending_){auto r=inbox_.take();if(r){pending_=false;if(r->error!=Error::None||r->records.size()!=1)return fail("measurement request rejected ("+std::to_string(unsigned(r->error))+")");
                const auto &c=r->records[0];if(c.cell!=slot_||!c.generation||(ids_[slot_]&&c.generation!=ids_[slot_]))return fail("measurement generation mismatch");
                ids_[slot_]=c.generation;states_[slot_]=c.state;
                if(c.state==State::Valid){slot_=kCells;return Tick::Complete;}
                if(c.state!=State::Recording)return fail(std::string("measurement ")+state_name(c.state)+" reason="+std::to_string(unsigned(c.reason)));
            }else if(now-sent_>=std::chrono::seconds(6))return fail("measurement response timed out");}
        if(!pending_&&now-sent_>=std::chrono::seconds(1))send(Request{1,Operation::Get,0,"",{{slot_,ids_[slot_]}}},now);
        return Tick::Running;
    }
private:
    Tick fail(std::string text){error_=std::move(text);return Tick::Invalid;}
    std::uint64_t next(ClientTime now){token_=std::max(token_+1,std::uint64_t(now.time_since_epoch().count()));return token_;}
    void send(Request q,ClientTime now){q.token=next(now);pending_=true;sent_=now;inbox_.expect(q.token);send_(q);}
    Inbox &inbox_;Send send_;unsigned slot_=kCells;bool pending_=false;std::uint64_t token_=0;std::array<std::uint64_t,kCells> ids_{};std::array<State,kCells> states_{};ClientTime sent_{},deadline_{};std::string error_;
};
} // namespace measurement
