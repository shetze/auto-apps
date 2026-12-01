#pragma once
// Synthetic workload timing and windowed measurements shared by Engine/MM.
// A work-interference threshold is NOT a functional safety deadline.
#include "demo-health.hpp"
#include "demo-modes.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <fstream>
#include <iostream>
#include <sstream>
#include <fcntl.h>
#include <unistd.h>
#include <ctime>
#include <pthread.h>

namespace demo_cpu {
using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
using Ms = std::chrono::milliseconds;
inline double ms(Clock::duration d) { return std::chrono::duration<double,std::milli>(d).count(); }
inline unsigned env(const char *key,unsigned fallback,unsigned lo,unsigned hi) {
    const char *s = std::getenv(key);
    if (!s || !*s) return fallback;
    char *end = nullptr; errno = 0;
    unsigned long value = std::strtoul(s,&end,10);
    if (*s < '0' || *s > '9' || !end || *end || errno || value < lo || value > hi) {
        std::cerr << "CPU demo: invalid " << key << " (expected " << lo << ".." << hi
                  << "); using " << fallback << '\n';
        return fallback;
    }
    return static_cast<unsigned>(value);
}
struct Config {
    unsigned period_ms = 100, deadline_ms = 100;
    static Config read(const char *period_key,const char *deadline_key) {
        const auto period = env(period_key,100,5,2000);
        return {period,env(deadline_key,period,1,period)};
    }
    unsigned budget(const char *key) const { return env(key,0,0,period_ms); }
};
inline std::uint32_t bounded(double v) {
    if (!(v > 0)) return 0;
    return static_cast<std::uint32_t>(std::min<double>(0xfffffffeu,std::round(v)));
}
inline std::uint32_t positive_ms(double v) { return v > 0 ? std::max(1u,bounded(v)) : 0; }
inline void add(std::uint32_t &a,std::uint64_t b=1) {
    a = static_cast<std::uint32_t>(std::min<std::uint64_t>(0xfffffffeu,std::uint64_t(a)+b));
}
inline std::uint64_t thread_cpu_ns() {
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts) != 0) std::abort();
    return std::uint64_t(ts.tv_sec)*1000000000ULL+std::uint64_t(ts.tv_nsec);
}
// Observe the worker's absolute CPU clock at the reporting boundary, so
// work spanning two reporting windows is not attributed entirely to one.
inline std::uint64_t read_thread_cpu(pthread_t thread) {
    clockid_t clock; timespec ts{};
    if (pthread_getcpuclockid(thread,&clock)!=0 || clock_gettime(clock,&ts)!=0) return UINT64_MAX;
    return std::uint64_t(ts.tv_sec)*1000000000ULL+std::uint64_t(ts.tv_nsec);
}
// Adapt clock sampling to ~250us of thread CPU per batch. This reduces
// clock_gettime syscalls without changing the configured CPU time budget.
inline void work(std::chrono::microseconds budget) {
    const auto start = thread_cpu_ns(), duration = std::uint64_t(budget.count())*1000u;
    std::uint64_t previous = start, state = 0x9e3779b97f4a7c15ULL;
    thread_local unsigned batch = 16384;
    unsigned count = batch;
    while (previous-start < duration) {
        for (unsigned i=0;i<count;++i) {
            state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        }
        const auto now = thread_cpu_ns(), elapsed = std::max<std::uint64_t>(1,now-previous);
        const auto estimated = std::uint64_t(count)*250000ULL/elapsed;
        batch = static_cast<unsigned>(std::max<std::uint64_t>(1024,std::min<std::uint64_t>(1048576,estimated)));
        previous = now;
        if (now-start >= duration) break;
        count = static_cast<unsigned>(std::max<std::uint64_t>(1024,
            std::min<std::uint64_t>(batch,std::uint64_t(count)*(duration-(now-start))/elapsed)));
    }
    thread_local volatile std::uint64_t sink = 0;
    sink ^= state;
}
// Open once per worker. No subprocess, no parsing of the entire task list.
// A missing/disabled schedstat interface is unknown, never a measured zero.
class Runqueue {
public:
    Runqueue() {
        unsigned enabled=0;
        std::ifstream("/proc/sys/kernel/sched_schedstats") >> enabled;
        if (enabled) fd_=open("/proc/thread-self/schedstat",O_RDONLY|O_CLOEXEC);
    }
    ~Runqueue() { if (fd_ >= 0) close(fd_); }
    Runqueue(const Runqueue&)=delete;
    Runqueue& operator=(const Runqueue&)=delete;
    bool read(std::uint64_t &waiting) const {
        if (fd_<0) return false;
        char buf[128]{};
        const auto n=pread(fd_,buf,sizeof buf-1,0);
        unsigned long long runtime=0,wait=0,slices=0;
        if (n<=0 || std::sscanf(buf,"%llu %llu %llu",&runtime,&wait,&slices)!=3) return false;
        waiting=wait; return true;
    }
private:
    int fd_=-1;
};
struct Steal {
    bool read(std::uint32_t &percent) {
        std::ifstream in("/proc/stat"); std::string label;
        std::uint64_t user,nice,sys,idle,io,irq,soft,steal;
        if (!(in>>label>>user>>nice>>sys>>idle>>io>>irq>>soft>>steal) || label!="cpu") return false;
        const auto total=user+nice+sys+idle+io+irq+soft+steal;
        const bool ok=seen && total>last_total && steal>=last_steal;
        if (ok) percent=bounded(10000.0*(steal-last_steal)/(total-last_total));
        seen=true; last_total=total; last_steal=steal; return ok;
    }
    bool seen=false; std::uint64_t last_total=0,last_steal=0;
};
// Releases stay anchored. Never replay expired jobs; if a slot is still
// available, start it late (its deadline is unchanged). Count skipped slots.
inline std::uint64_t skip_before(Time &release,Time now,Ms period) {
    if (now < release+period) return 0;
    auto count=(now-release)/period;
    release += period*count;
    return static_cast<std::uint64_t>(count);
}
inline std::uint64_t advance_release(Time &release,Time now,Ms period) {
    release += period;
    // Do not discard a partially available slot for a tiny clock/work
    // overhead at 100% demand. Only completely expired slots are skipped.
    return skip_before(release,now,period);
}
struct Sample {
    double target_ms=0, cpu_ms=0, work_ms=0, work_off_ms=0, work_overrun_ms=0,
           cycle_overrun_ms=0, release_late_ms=0, runqueue_ms=-1;
};
inline Sample measure(Time release, Time started, Time ended, std::uint64_t cpu_ns,
                      double target, unsigned deadline, double runqueue=-1) {
    Sample s;
    s.target_ms=target; s.cpu_ms=cpu_ns/1000000.0; s.work_ms=ms(ended-started);
    s.work_off_ms=std::max(0.0,s.work_ms-s.cpu_ms);
    s.work_overrun_ms=std::max(0.0,s.work_ms-(target*1.10+10.0));
    s.cycle_overrun_ms=std::max(0.0,ms(ended-(release+Ms(deadline))));
    s.release_late_ms=std::max(0.0,ms(started-release)); s.runqueue_ms=runqueue;
    return s;
}
// All record/take calls must be serialized by the caller. Window stats are
// consumed once per heartbeat; cumulative counters never reset on tuning.
class Window {
public:
    explicit Window(Config cfg,Time now=Clock::now()):cfg_(cfg),started_(now) {}
    void record(const Sample &s,Time now) {
        add(samples_); cpu_+=s.cpu_ms; wall_+=s.work_ms; off_+=s.work_off_ms;
        max_off_=std::max(max_off_,s.work_off_ms); max_work_=std::max(max_work_,s.work_overrun_ms);
        max_cycle_=std::max(max_cycle_,s.cycle_overrun_ms);
        max_release_=std::max(max_release_,s.release_late_ms);
        if (s.runqueue_ms < 0) runqueue_known_=false;
        else { queue_+=s.runqueue_ms; max_queue_=std::max(max_queue_,s.runqueue_ms); }
        if (s.work_overrun_ms>0) { add(work_misses_); add(total_work_); warn_=now+std::chrono::seconds(2); }
        if (s.cycle_overrun_ms>0) { add(cycle_misses_); add(total_cycle_); warn_=now+std::chrono::seconds(2); }
    }
    void skipped(std::uint64_t n,Time now) {
        if (n) { add(skipped_,n); add(total_skipped_,n); warn_=now+std::chrono::seconds(2); }
    }
    void take(demo_health::Message &h,Time now,bool active,std::uint64_t worker_ns=UINT64_MAX) {
        h.window_valid=true; h.cpu_active=active; h.window_sequence=++sequence_;
        h.window_ms=bounded(ms(now-started_)); h.cpu_samples=samples_;
        h.cpu_period_ms=cfg_.period_ms; h.cycle_deadline_ms=cfg_.deadline_ms;
        h.cpu_metrics_valid=samples_!=0 || !active;
        h.cpu= !active ? demo_health::Level::Normal : now < warn_ ? demo_health::Level::Degraded :
                samples_ ? demo_health::Level::Normal : demo_health::Level::Unknown;
        // Fall back to completed-work accounting for the initial window or
        // unavailable worker clock; diagnostic work sums are always per job.
        const double cpu_ms = worker_ns!=UINT64_MAX && previous_cpu_ns_!=UINT64_MAX &&
            worker_ns>=previous_cpu_ns_ ? (worker_ns-previous_cpu_ns_)/1000000.0 : cpu_;
        previous_cpu_ns_=worker_ns;
        h.cpu_share_centi_percent=bounded(std::min(10000.0,10000.0*cpu_ms/std::max(0.001,ms(now-started_))));
        h.cpu_wall_ms=bounded(wall_); h.cpu_off_ms=bounded(off_); h.cpu_overrun_ms=positive_ms(max_work_);
        h.cpu_deadline_misses=total_work_; h.work_misses=work_misses_; h.cycle_misses=cycle_misses_;
        h.skipped_releases=skipped_; h.cycle_misses_total=total_cycle_; h.skipped_total=total_skipped_;
        h.max_work_off_ms=bounded(max_off_); h.max_cycle_overrun_ms=positive_ms(max_cycle_);
        h.max_release_late_ms=samples_?bounded(max_release_):demo_health::kUnknown;
        h.runqueue_ms=runqueue_known_ && samples_ ? bounded(queue_) : demo_health::kUnknown;
        h.max_runqueue_ms=runqueue_known_ && samples_ ? bounded(max_queue_) : demo_health::kUnknown;
        h.guest_steal_centi_percent=demo_health::kUnknown; steal_.read(h.guest_steal_centi_percent);
        if (!active) warn_=Time{};
        started_=now; samples_=work_misses_=cycle_misses_=skipped_=0;
        cpu_=wall_=off_=max_off_=max_work_=max_cycle_=max_release_=queue_=max_queue_=0; runqueue_known_=true;
    }
private:
    Config cfg_; Time started_,warn_{}; Steal steal_;
    std::uint32_t sequence_=0,samples_=0,work_misses_=0,cycle_misses_=0,skipped_=0;
    std::uint32_t total_work_=0,total_cycle_=0,total_skipped_=0;
    double cpu_=0,wall_=0,off_=0,max_off_=0,max_work_=0,max_cycle_=0,max_release_=0,queue_=0,max_queue_=0;
    bool runqueue_known_=true;
    std::uint64_t previous_cpu_ns_=UINT64_MAX;
};
inline void log(const char *name,const demo_health::Message &h) {
    std::ostringstream line;
    line << name << ": CPU demo metrics: window=" << h.window_ms << "ms samples=" << h.cpu_samples
              << " active=" << h.cpu_active << " period=" << h.cpu_period_ms << "ms cycle_deadline=" << h.cycle_deadline_ms
              << "ms cpu_share=" << h.cpu_share_centi_percent/100.0 << "% work_wall=" << h.cpu_wall_ms << "ms work_off=" << h.cpu_off_ms
              << "ms max_work_off=" << h.max_work_off_ms << "ms runqueue=";
    if (h.runqueue_ms==demo_health::kUnknown) line << "unknown"; else line << h.runqueue_ms << "ms";
    line << " max_runqueue=";
    if (h.max_runqueue_ms==demo_health::kUnknown) line << "unknown"; else line << h.max_runqueue_ms << "ms";
    line << " max_overrun=" << h.cpu_overrun_ms << "ms misses=" << h.work_misses
              << " misses_total=" << h.cpu_deadline_misses << " cycle_misses=" << h.cycle_misses
              << " cycle_misses_total=" << h.cycle_misses_total << " max_cycle_overrun=" << h.max_cycle_overrun_ms
              << "ms skipped=" << h.skipped_releases << " skipped_total=" << h.skipped_total;
    if (h.phase_late_ms!=demo_health::kUnknown) line << " phase_late_max=" << h.phase_late_ms << "ms";
    if (h.guest_steal_centi_percent!=demo_health::kUnknown) line << " guest_steal=" << h.guest_steal_centi_percent/100.0 << "%";
    std::cout << line.str() << '\n';
}
} // namespace demo_cpu
