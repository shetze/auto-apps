#pragma once
// Bounded binary protocol, separate from controller tuning and status.
#include "controller-protocol.hpp"
#include <algorithm>
#include <string>
#include <utility>

namespace measurement {
using controller::Bytes; using controller::put; using controller::get;
constexpr unsigned kCells=10, kMaxLabel=40, kMinDuration=2000, kMaxDuration=300000;
constexpr std::uint32_t kMissing=0xffffffffu;
constexpr std::uint64_t kMissing64=0xffffffffffffffffull;
enum class Operation : std::uint32_t { Start=1, Get=2, Abort=3, Clear=4 };
enum class State : std::uint32_t { Empty=0, Recording=1, Valid=2, Invalid=3, Aborted=4 };
enum class Error : std::uint32_t { None=0, Busy=1, Unavailable=2, Denied=3, Invalid=4, Generation=5 };
enum class Reason : std::uint32_t { None=0, Stale=1, Configuration=2, Counter=3, Timing=4, Source=5, Operator=6 };
inline const char *state_name(State s) {
    switch(s) {case State::Empty:return "EMPTY";case State::Recording:return "RECORDING";case State::Valid:return "VALID";case State::Invalid:return "INVALID";case State::Aborted:return "ABORTED";}return "UNKNOWN";
}
inline void put64(Bytes &b,std::uint64_t v) {put(b,v>>32);put(b,v);}
inline std::uint64_t get64(const std::uint8_t *p) {return (std::uint64_t(get(p))<<32)|get(p+4);}
inline bool label_ok(const std::string &s) {
    return !s.empty() && s.size()<=kMaxLabel && std::all_of(s.begin(),s.end(),[](unsigned char c){return c>=32&&c<=126;});
}
struct Ref {unsigned cell=0; std::uint64_t generation=0;}; // 0 selects latest (read only)
struct Request {std::uint64_t token=0; Operation op=Operation::Get; unsigned duration_ms=0; std::string label; std::vector<Ref> cells;};
inline bool valid(const Request &r) {
    if(!r.token || r.op<Operation::Start || r.op>Operation::Clear || r.cells.empty() || r.cells.size()>kCells) return false;
    unsigned seen=0;for(auto c:r.cells){if(c.cell>=kCells || (seen&(1u<<c.cell)))return false;seen|=1u<<c.cell;}
    if(r.op==Operation::Start) return r.cells.size()==1 && !r.cells[0].generation && r.duration_ms>=kMinDuration&&r.duration_ms<=kMaxDuration&&label_ok(r.label);
    if(r.duration_ms || !r.label.empty())return false;
    return r.op==Operation::Get || (r.cells.size()==1 && r.cells[0].generation);
}
inline Bytes encode(const Request &r) {
    if(!valid(r))return {}; Bytes b;put(b,0x414d5131);put64(b,r.token);put(b,unsigned(r.op));put(b,r.duration_ms);put(b,r.cells.size());put(b,r.label.size());
    for(auto c:r.cells){put(b,c.cell);put64(b,c.generation);}b.insert(b.end(),r.label.begin(),r.label.end());return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Request &out) {
    if(!p||n<28||get(p)!=0x414d5131)return false;
    const auto count=get(p+20),len=get(p+24);if(count>kCells||len>kMaxLabel||n!=28+12*count+len)return false;
    Request r; r.token=get64(p+4);r.op=static_cast<Operation>(get(p+12));r.duration_ms=get(p+16);
    for(unsigned i=0;i<count;++i)r.cells.push_back({get(p+28+12*i),get64(p+32+12*i)});
    r.label.assign(reinterpret_cast<const char*>(p+28+12*count),len);if(!valid(r))return false;out=std::move(r);return true;
}
// All quantities are observations, not safety bounds. CPU uses centipercent;
// source counter deltas are from the first/last fresh report. RAM is allocated
// demo RAM (not RSS); absent metrics retain the explicit sentinel.
struct Metrics {
    std::uint32_t samples=0,cpu_mean=kMissing,work=kMissing,cycle=kMissing,skipped=kMissing,
        max_work_ms=kMissing,max_cycle_ms=kMissing,max_off_ms=kMissing,
        mutex_contentions=kMissing,mutex_timeouts=kMissing,mutex_recoveries=kMissing,mutex_errors=kMissing,
        mutex_max_wait_ms=kMissing,mutex_max_hold_ms=kMissing;
    std::uint64_t ram_peak=kMissing64;
};
constexpr unsigned kMetricWords=16;
inline void put_metrics(Bytes &b,const Metrics &m) {
    for(auto v:{m.samples,m.cpu_mean,m.work,m.cycle,m.skipped,m.max_work_ms,m.max_cycle_ms,m.max_off_ms,m.mutex_contentions,m.mutex_timeouts,m.mutex_recoveries,m.mutex_errors,m.mutex_max_wait_ms,m.mutex_max_hold_ms})put(b,v);
    put64(b,m.ram_peak);
}
inline void read_metrics(const std::uint8_t *p,Metrics &m) {
    for(auto *v:{&m.samples,&m.cpu_mean,&m.work,&m.cycle,&m.skipped,&m.max_work_ms,&m.max_cycle_ms,&m.max_off_ms,&m.mutex_contentions,&m.mutex_timeouts,&m.mutex_recoveries,&m.mutex_errors,&m.mutex_max_wait_ms,&m.mutex_max_hold_ms}){*v=get(p);p+=4;}m.ram_peak=get64(p);
}
struct Record {
    unsigned cell=0; std::uint64_t generation=0; State state=State::Empty; Reason reason=Reason::None;
    unsigned requested_ms=0,elapsed_ms=0; std::uint64_t started_ms=0,ended_ms=0;
    std::string label; controller::Snapshot configuration{}; std::array<Metrics,4> metrics{};
};
struct Reply {std::uint64_t token=0; Error error=Error::None; std::vector<Record> records;};
constexpr std::size_t kRecordFixed=48+controller::kSnapshotBytes+4*kMetricWords*4;
inline Bytes encode(const Reply &r) {
    if(!r.token||r.error>Error::Generation||r.records.size()>kCells||(r.error!=Error::None&&!r.records.empty()))return {};
    Bytes b;put(b,0x414d5231);put64(b,r.token);put(b,unsigned(r.error));put(b,r.records.size());
    for(const auto &c:r.records){
        if(c.cell>=kCells||c.label.size()>kMaxLabel||(!c.label.empty()&&!label_ok(c.label)))return {};
        put(b,c.cell);put64(b,c.generation);put(b,unsigned(c.state));put(b,unsigned(c.reason));put(b,c.requested_ms);put(b,c.elapsed_ms);put64(b,c.started_ms);put64(b,c.ended_ms);put(b,c.label.size());
        auto config=controller::encode(c.configuration);b.insert(b.end(),config.begin(),config.end());
        for(const auto &m:c.metrics)put_metrics(b,m);b.insert(b.end(),c.label.begin(),c.label.end());
    }return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Reply &out) {
    if(!p||n<20||get(p)!=0x414d5231||!get64(p+4)||get(p+12)>unsigned(Error::Generation)||get(p+16)>kCells||(get(p+12)&&get(p+16)))return false;
    Reply r; r.token=get64(p+4);r.error=static_cast<Error>(get(p+12));auto count=get(p+16);std::size_t pos=20;unsigned seen=0;
    for(unsigned i=0;i<count;++i){
        if(n-pos<kRecordFixed)return false;const auto *q=p+pos;auto len=get(q+44);if(len>kMaxLabel||n-pos-kRecordFixed<len)return false;
        Record c;c.cell=get(q);c.generation=get64(q+4);c.state=static_cast<State>(get(q+12));c.reason=static_cast<Reason>(get(q+16));c.requested_ms=get(q+20);c.elapsed_ms=get(q+24);c.started_ms=get64(q+28);c.ended_ms=get64(q+36);
        if(c.cell>=kCells||(seen&(1u<<c.cell))||c.state>State::Aborted||c.reason>Reason::Operator)return false;seen|=1u<<c.cell;
        if(!controller::decode_snapshot(q+48,controller::kSnapshotBytes,c.configuration))return false;
        for(unsigned j=0;j<4;++j)read_metrics(q+48+controller::kSnapshotBytes+j*kMetricWords*4,c.metrics[j]);
        c.label.assign(reinterpret_cast<const char*>(q+kRecordFixed),len);
        if(c.state==State::Empty ? (c.generation||len) : (!c.generation||!label_ok(c.label)||c.requested_ms<kMinDuration||c.requested_ms>kMaxDuration))return false;
        r.records.push_back(std::move(c));pos+=kRecordFixed+len;
    }if(pos!=n)return false;out=std::move(r);return true;
}
} // namespace measurement
