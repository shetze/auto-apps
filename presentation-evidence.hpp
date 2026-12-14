#pragma once
#include "controller-protocol.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <string>

namespace presentation {
// Fixed 30-second experiment. Controller work_total and cycle_total are
// source counters, not counts in the rolling diagnostics window. Never
// subtract across a reset, stale sample, configuration change or pause.
using Clock=std::chrono::steady_clock;
using Time=Clock::time_point;
struct Result {
    bool valid=false;
    double seconds=0;
    std::array<double,2> cpu{};
    std::array<std::uint32_t,2> work{},cycle{},skipped{};
    std::uint32_t qm_weight=0, engine_mask=0, multimedia_mask=0;
};
class Measurements {
public:
    enum : unsigned { duration_seconds=30 };
    const std::array<Result,3>& results() const { return results_; }
    bool active() const { return active_; }
    bool complete(unsigned slot) const { return slot<3 && results_[slot].valid; }
    void clear() { *this=Measurements{}; }
    void cancel() { active_=false; }
    static bool usable(const controller::Snapshot &s) {
        using K=controller::Knob;
        if(s.auto_enabled!=0) return false;
        for(unsigned j:{1u,2u}) {
            const auto &n=s.nodes[j]; const auto &d=n.cpu;
            if(!n.available || n.health==4 || n.age_ms>4000 || !d.window_valid || !d.active || d.share==0xffffffffu) return false;
            for(auto k:{K::Affinity,K::CpuWeight,K::DemoCpu,K::SharedMutex,K::DemoMutex,K::RtPriority})
                if(n.statuses[controller::index(k)]!=controller::Status::Ok) return false;
        }
        return s.nodes[0].statuses[controller::index(K::CpuWeight)]==controller::Status::Ok;
    }
    // The bundled A/B/C experiment assumes these confirmed factory-derived
    // settings. Reject mislabeled windows instead of comparing different loads.
    static bool experiment(unsigned slot,const controller::Snapshot &s) {
        using K=controller::Knob;
        auto value=[&](unsigned j,K k) {return s.nodes[j].values[controller::index(k)];};
        if(slot>=3 || !usable(s) || value(0,K::CpuWeight)!=(slot==0?0u:31u) ||
            value(1,K::Affinity)!=2 || value(2,K::Affinity)!=(slot==2?1u:2u) ||
            value(1,K::DemoCpu)!=80 || value(2,K::DemoCpu)!=50) return false;
        for(unsigned j:{1u,2u}) {
            if(value(j,K::SharedMutex)!=0 || value(j,K::DemoMutex)!=0 || value(j,K::RtPriority)!=0 ||
               s.nodes[j].cpu.period_ms!=100) return false;
        }
        return true;
    }
    bool start(unsigned slot,Time now,const controller::Snapshot &s,const std::array<std::uint32_t,2> &source_seq={{0,0}}) {
        if(active_ || slot>=3 || !usable(s)) return false;
        slot_=slot; results_[slot]={}; active_=true; start_=now; first_=last_=s; source_seq_=source_seq;
        count_=1; for(unsigned j=0;j<2;++j) sum_[j]=s.nodes[j+1].cpu.share;
        return true;
    }
    enum class Tick { Running, Complete, Invalid };
    Tick tick(Time now,const controller::Snapshot &s,bool stable,const std::array<std::uint32_t,2> &source_seq={{0,0}}) {
        if(!active_) return Tick::Invalid;
        if(!stable || !usable(s) || s.sequence<last_.sequence || now-start_>std::chrono::seconds(duration_seconds+2)) return invalid();
        for(unsigned j=0;j<2;++j) if(source_seq[j]<source_seq_[j]) return invalid();
        source_seq_=source_seq;
        for(unsigned j=0;j<3;++j) {
            using K=controller::Knob;
            for(auto k:{K::CpuWeight,K::Affinity,K::DemoCpu,K::DemoMutex,K::SharedMutex,K::RtPriority}) {
                if(j==0 && k!=K::CpuWeight && k!=K::Affinity) continue;
                const auto i=controller::index(k);
                if(s.nodes[j].values[i]!=first_.nodes[j].values[i]) return invalid();
            }
        }
        for(unsigned j=1;j<=2;++j) {
            const auto &d=s.nodes[j].cpu; const auto &old=last_.nodes[j].cpu;
            if(d.work_total<old.work_total || d.cycle_total<old.cycle_total || d.skipped_total<old.skipped_total) return invalid();
        }
        if(s.sequence==last_.sequence) return Tick::Running;
        ++count_; for(unsigned j=0;j<2;++j) sum_[j]+=s.nodes[j+1].cpu.share;
        last_=s;
        if(now-start_<std::chrono::seconds(duration_seconds)) return Tick::Running;
        auto &r=results_[slot_]; r.valid=true; r.seconds=std::chrono::duration<double>(now-start_).count();
        r.qm_weight=s.nodes[0].values[controller::index(controller::Knob::CpuWeight)];
        r.engine_mask=s.nodes[1].values[controller::index(controller::Knob::Affinity)];
        r.multimedia_mask=s.nodes[2].values[controller::index(controller::Knob::Affinity)];
        for(unsigned j=0;j<2;++j) {
            const auto &a=first_.nodes[j+1].cpu; const auto &b=s.nodes[j+1].cpu;
            r.cpu[j]=double(sum_[j])/count_/100.; r.work[j]=b.work_total-a.work_total;
            r.cycle[j]=b.cycle_total-a.cycle_total; r.skipped[j]=b.skipped_total-a.skipped_total;
        }
        active_=false; return Tick::Complete;
    }
    unsigned slot() const { return slot_; }
private:
    Tick invalid() { active_=false; return Tick::Invalid; }
    bool active_=false; unsigned slot_=0, count_=0; Time start_{};
    std::array<std::uint32_t,2> source_seq_{};
    std::array<std::uint64_t,2> sum_{}; std::array<Result,3> results_{};
    controller::Snapshot first_{},last_{};
};
} // namespace presentation
