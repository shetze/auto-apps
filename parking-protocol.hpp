#pragma once
#include "drive-protocol.hpp"
#include <algorithm>

namespace parking {
// Fixed obstacle FRONT is 6 m behind the current parking scene origin.
constexpr std::int64_t kObstacleMm=-6000;
constexpr std::int32_t kMinMm=400, kStopMm=650, kReleaseMm=1500, kCameraOffMm=5000;
constexpr auto kFresh=std::chrono::milliseconds(600);
constexpr std::int32_t kMaxRangeMm=100000;
inline std::int32_t distance(const drive::Motion &m) {
    const auto position_mm=m.position_mm-m.parking_origin_mm;
    return static_cast<std::int32_t>(std::max(-std::int64_t(kMaxRangeMm),std::min(position_mm-kObstacleMm,std::int64_t(kMaxRangeMm))));
}
// PAR1: a range tied to a specific ATV1 motion heartbeat, not to camera frames.
// Signed clearance preserves penetration instead of masquerading as 'no echo'.
struct Range {
    std::uint32_t motion_sequence=0;
    std::int64_t position_mm=0;
    std::int32_t distance_mm=0;
};
inline Range sample(const drive::Motion &m) { return {m.sequence,m.position_mm,distance(m)}; }
inline controller::Bytes encode(const Range &r) {
    controller::Bytes b;
    for(auto v:{0x50415231u,r.motion_sequence,
        static_cast<std::uint32_t>(static_cast<std::uint64_t>(r.position_mm)>>32),
        static_cast<std::uint32_t>(r.position_mm),static_cast<std::uint32_t>(r.distance_mm)}) controller::put(b,v);
    return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Range &r) {
    if(!p||n!=20||controller::get(p)!=0x50415231u||!controller::get(p+4)) return false;
    const auto pos=(std::uint64_t(controller::get(p+8))<<32)|controller::get(p+12);
    const auto signed_pos=pos<=0x7fffffffffffffffULL?static_cast<std::int64_t>(pos):-1-static_cast<std::int64_t>(~pos);
    const auto raw=controller::get(p+16);
    const auto d=raw<=0x7fffffffu?std::int64_t(raw):std::int64_t(raw)-0x100000000LL;
    if(signed_pos < -1000000000000LL || signed_pos > 1000000000000LL || d < -kMaxRangeMm || d > kMaxRangeMm) return false;
    r={controller::get(p+4),signed_pos,static_cast<std::int32_t>(d)}; return true;
}
enum class State:std::uint32_t { Inactive, Approach, Limiting, Blocked, Clearing, Fault };
inline const char *label(State s) {
    switch(s) {
    case State::Inactive:return ""; case State::Approach:return "PA:ON";
    case State::Limiting:return "PA:LIM"; case State::Blocked:return "PA:STOP";
    case State::Clearing:return "PA:CLR"; case State::Fault:return "PA:ERR";
    } return "PA:ERR";
}
// PAS1 Controller-owned assist state (not inferred by the QM UI).
struct Report { std::uint32_t sequence=0; State state=State::Inactive; };
inline controller::Bytes encode(const Report &r) {
    controller::Bytes b; for(auto v:{0x50415331u,r.sequence,static_cast<std::uint32_t>(r.state)}) controller::put(b,v); return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Report &r) {
    if(!p||n!=12||controller::get(p)!=0x50415331u||!controller::get(p+4)||controller::get(p+8)>5) return false;
    r={controller::get(p+4),static_cast<State>(controller::get(p+8))}; return true;
}
} // namespace parking
