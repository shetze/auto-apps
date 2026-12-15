#pragma once
#include "controller-measurement-protocol.hpp"
#include "demo-health.hpp"
#include <chrono>

namespace measurement {
using Clock=std::chrono::steady_clock; using Time=Clock::time_point;
using Health=std::array<demo_health::Message,4>;
using Times=std::array<Time,4>;
// Owned by Controller, serialized with its status state. No allocation of
// sample histories, disk I/O, network I/O or work in the Drive Guardian.
class Store {
public:
    Store(){for(unsigned i=0;i<kCells;++i)cells_[i].cell=i;}
    bool active() const {return active_<kCells;}
    const Record &cell(unsigned i) const {return cells_.at(i);}
    void invalidate(Reason reason,Time now) {if(active()) finish(State::Invalid,reason,now);}
    bool observing(unsigned node) const {return active()&&node<4&&observed_[node];}
    static bool regressed(const demo_health::Message &a,const demo_health::Message &b) {
        return b.sequence<a.sequence||b.cpu_deadline_misses<a.cpu_deadline_misses||b.cycle_misses_total<a.cycle_misses_total||b.skipped_total<a.skipped_total||
               (a.shared_mutex.valid&&b.shared_mutex.valid&&(b.shared_mutex.contentions<a.shared_mutex.contentions||b.shared_mutex.timeouts<a.shared_mutex.timeouts||b.shared_mutex.recoveries<a.shared_mutex.recoveries||b.shared_mutex.errors<a.shared_mutex.errors)) || (a.window_valid&&b.window_valid&&b.window_sequence<a.window_sequence);
    }
    static bool fresh(unsigned i,Time now,const controller::Snapshot &s,const Times &times) {
        return s.nodes[i].available && s.nodes[i].health!=0 && s.nodes[i].health!=4 &&
            times[i]!=Time{} && now>=times[i] && now-times[i]<=std::chrono::seconds(4);
    }
    static bool confirmed(const controller::Snapshot &s) {
        if(s.auto_enabled||s.auto_pending||s.last.status==controller::Status::Pending)return false;
        for(unsigned j=0;j<3;++j) for(unsigned k=0;k<controller::knob_count(j);++k)
            if(s.nodes[j].statuses[k]!=controller::Status::Ok && s.nodes[j].statuses[k]!=controller::Status::Unsupported)return false;
        return true;
    }
    Reply request(const Request &r,Time now,const controller::Snapshot &s,const Health &h,const Times &times,bool ready,bool writable) {
        Reply out;out.token=r.token;
        if(!valid(r)){out.error=Error::Invalid;return out;}
        if(r.op==Operation::Get){
            for(auto ref:r.cells)if(ref.generation && cells_[ref.cell].generation!=ref.generation){out.error=Error::Generation;return out;}
            for(auto ref:r.cells)out.records.push_back(cells_[ref.cell]);return out;
        }
        if(!writable){out.error=Error::Denied;return out;}
        auto ref=r.cells.front();auto &c=cells_[ref.cell];
        if(r.op==Operation::Start){
            if(active()){out.error=Error::Busy;return out;}
            if(!ready||!confirmed(s)||!fresh(1,now,s,times)||!fresh(2,now,s,times)){out.error=Error::Unavailable;return out;}
            // The globally monotonic clock on this host distinguishes controller
            // process restarts in the same boot. A reboot loses all cells.
            auto stamp=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
            generation_=std::max(generation_+1,stamp);c=Record{};c.cell=ref.cell;c.generation=generation_;c.state=State::Recording;c.label=r.label;c.requested_ms=r.duration_ms;c.started_ms=millis(now);c.configuration=s;
            active_=ref.cell;start_=now;last_tick_=now;first_=last_=h;last_times_=times;sums_={};counts_={};observed_={};
            for(unsigned i=1;i<4;++i){observed_[i]=fresh(i,now,s,times);if(observed_[i])sample(i,h[i],c.metrics[i]);}
        }else{
            if(c.generation!=ref.generation){out.error=Error::Generation;return out;}
            if(r.op==Operation::Abort){if(active_!=ref.cell){out.error=Error::Invalid;return out;}finish(State::Aborted,Reason::Operator,now);}
            else {if(active_==ref.cell){out.error=Error::Busy;return out;}c=Record{};c.cell=ref.cell;}
        }
        out.records.push_back(c);return out;
    }
    void tick(Time now,const controller::Snapshot &s,const Health &h,const Times &times,bool ready) {
        if(!active())return;
        auto &c=cells_[active_];c.elapsed_ms=unsigned(std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::milliseconds>(now-start_).count()));
        if(!ready){invalidate(Reason::Source,now);return;}
        if(!confirmed(s)){invalidate(Reason::Configuration,now);return;}
        if(now<last_tick_||now-start_>std::chrono::milliseconds(c.requested_ms+2500)||now-last_tick_>std::chrono::seconds(4)){invalidate(Reason::Timing,now);return;}
        for(unsigned j=0;j<4;++j){
            if(j==3&&!observed_[j])continue;
            const auto &a=c.configuration.nodes[j],&b=s.nodes[j];
            for(unsigned k=0;k<controller::knob_count(j);++k) if(a.values[k]!=b.values[k]||a.statuses[k]!=b.statuses[k]){invalidate(Reason::Configuration,now);return;}
            if(a.parent_mask!=b.parent_mask){invalidate(Reason::Configuration,now);return;}
        }
        bool all_updated=true;
        for(unsigned i=1;i<4;++i) if(observed_[i]){
            if(!fresh(i,now,s,times)){invalidate(Reason::Stale,now);return;}
            if(times[i]<=last_times_[i]){all_updated=false;continue;}
            const auto &a=last_[i], &b=h[i];
            if(b.sequence==a.sequence){all_updated=false;continue;}
            if(regressed(a,b)){invalidate(Reason::Counter,now);return;}
            if(a.window_valid!=b.window_valid||a.cpu_active!=b.cpu_active||a.cpu_period_ms!=b.cpu_period_ms||a.cycle_deadline_ms!=b.cycle_deadline_ms||a.cpu_metrics_valid!=b.cpu_metrics_valid||a.ram_metrics_valid!=b.ram_metrics_valid||a.shared_mutex.valid!=b.shared_mutex.valid){invalidate(Reason::Source,now);return;}
            if(b.window_valid && b.window_sequence<a.window_sequence){invalidate(Reason::Counter,now);return;}
            last_[i]=b;last_times_[i]=times[i];sample(i,b,c.metrics[i]);
        }
        last_tick_=now;
        if(c.elapsed_ms<c.requested_ms)return;
        // Endpoint requires a new report from each observed source after the
        // nominal boundary (allow at most 2.5 seconds of scheduler jitter).
        for(unsigned i=1;i<4;++i)if(observed_[i]&&last_times_[i]<start_+std::chrono::milliseconds(c.requested_ms))return;
        (void)all_updated;
        for(unsigned i=1;i<4;++i)if(observed_[i]){
            const auto &a=first_[i],&b=last_[i];auto &m=c.metrics[i];
            if(counts_[i])m.cpu_mean=std::uint32_t(sums_[i]/counts_[i]);
            if(a.window_valid&&b.window_valid){m.work=b.cpu_deadline_misses-a.cpu_deadline_misses;m.cycle=b.cycle_misses_total-a.cycle_misses_total;m.skipped=b.skipped_total-a.skipped_total;}
            if(a.shared_mutex.valid&&b.shared_mutex.valid){m.mutex_contentions=b.shared_mutex.contentions-a.shared_mutex.contentions;m.mutex_timeouts=b.shared_mutex.timeouts-a.shared_mutex.timeouts;m.mutex_recoveries=b.shared_mutex.recoveries-a.shared_mutex.recoveries;m.mutex_errors=b.shared_mutex.errors-a.shared_mutex.errors;}
        }
        finish(State::Valid,Reason::None,now);
    }
private:
    static std::uint64_t millis(Time t){return std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count();}
    static void peak(std::uint32_t &a,std::uint32_t v){if(v!=kMissing)a=a==kMissing?v:std::max(a,v);}
    void sample(unsigned i,const demo_health::Message &h,Metrics &m){
        ++m.samples;if(h.cpu_metrics_valid){sums_[i]+=h.cpu_share_centi_percent;++counts_[i];}
        if(h.window_valid){peak(m.max_work_ms,h.cpu_overrun_ms);peak(m.max_cycle_ms,h.max_cycle_overrun_ms);peak(m.max_off_ms,h.max_work_off_ms);}
        if(h.ram_metrics_valid)m.ram_peak=m.ram_peak==kMissing64?h.ram_allocated_bytes:std::max(m.ram_peak,h.ram_allocated_bytes);
        if(h.shared_mutex.valid){peak(m.mutex_max_wait_ms,h.shared_mutex.max_wait_ms);peak(m.mutex_max_hold_ms,h.shared_mutex.max_hold_ms);}
    }
    void finish(State state,Reason reason,Time now){auto &c=cells_[active_];c.state=state;c.reason=reason;c.ended_ms=millis(now);c.elapsed_ms=unsigned(std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::milliseconds>(now-start_).count()));active_=kCells;}
    std::array<Record,kCells> cells_{};unsigned active_=kCells;std::uint64_t generation_=0;
    Time start_{},last_tick_{};Health first_{},last_{};Times last_times_{};
    std::array<bool,4> observed_{};std::array<std::uint64_t,4> sums_{};std::array<unsigned,4> counts_{};
};
} // namespace measurement
