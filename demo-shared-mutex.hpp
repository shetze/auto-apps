#pragma once
// Synthetic cross-partition dependency, NOT a safety-qualified lock.
#include "demo-mutex-metrics.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>

namespace demo_mutex {
constexpr const char *kDirectory="/run/auto-apps-shared";
constexpr const char *kPath="/run/auto-apps-shared/mutex";
constexpr std::uint32_t kMagic=0x41414d31u; // AAM1, native ABI, same image required
constexpr unsigned kTimeoutMs=50, kPollMs=20;
enum Mode : std::uint32_t { Off=0, Blocking=1, Timed=2 };
struct Shared { std::uint32_t magic; std::uint32_t size; pthread_mutex_t mutex; };
inline Shared *map_file(const char *path) {
    int fd=open(path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0) return nullptr;
    struct stat st{};
    void *p=MAP_FAILED;
    if(fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_size==sizeof(Shared))
        p=mmap(nullptr,sizeof(Shared),PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    close(fd);
    if(p==MAP_FAILED) return nullptr;
    auto *s=static_cast<Shared*>(p);
    if(s->magic!=kMagic || s->size!=sizeof(Shared)) {munmap(p,sizeof(Shared));return nullptr;}
    return s;
}
// Host-only initialization. Publish the inode only after pthread init; never
// replace a live lock on service restart. /run is recreated at system boot.
inline bool initialize(const char *path=kPath) {
    struct stat st{};
    if(lstat(path,&st)==0) {
        auto *s=map_file(path); if(!s) return false;
        munmap(s,sizeof(Shared)); return true;
    }
    if(errno!=ENOENT) return false;
    std::string tmp=std::string(path)+".XXXXXX";
    int fd=mkstemp(&tmp[0]); if(fd<0) return false;
    bool ok=false, initialized=false;
    if(fchmod(fd,0660)==0 && ftruncate(fd,sizeof(Shared))==0) {
        auto *s=static_cast<Shared*>(mmap(nullptr,sizeof(Shared),PROT_READ|PROT_WRITE,MAP_SHARED,fd,0));
        if(s!=MAP_FAILED) {
            pthread_mutexattr_t attr;
            if(pthread_mutexattr_init(&attr)==0) {
                initialized=pthread_mutexattr_setpshared(&attr,PTHREAD_PROCESS_SHARED)==0 &&
                    pthread_mutexattr_setrobust(&attr,PTHREAD_MUTEX_ROBUST)==0 &&
                    pthread_mutex_init(&s->mutex,&attr)==0;
                pthread_mutexattr_destroy(&attr);
            }
            if(initialized) {
                s->size=sizeof(Shared); s->magic=kMagic;
                ok=link(tmp.c_str(),path)==0;
                if(!ok) pthread_mutex_destroy(&s->mutex);
            }
            munmap(s,sizeof(Shared));
        }
    }
    close(fd); unlink(tmp.c_str());
    // Another initializer may have won the publication race.
    if(!ok) {auto *s=map_file(path);if(s){munmap(s,sizeof(Shared));ok=true;}}
    return ok;
}
using Clock=std::chrono::steady_clock;
inline std::uint32_t duration(Clock::duration d) {
    auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
    return static_cast<std::uint32_t>(std::min<std::int64_t>(0xfffffffeu,std::max<std::int64_t>(0,ms)));
}
inline void increment(std::uint32_t &v) {if(v<0xfffffffeu) ++v;}
inline timespec deadline_after(unsigned ms) {
    timespec t{}; clock_gettime(CLOCK_MONOTONIC,&t);
    t.tv_nsec+=long(ms)*1000000L; t.tv_sec+=t.tv_nsec/1000000000L; t.tv_nsec%=1000000000L;
    return t;
}
class Lock {
public:
    explicit Lock(const char *path=kPath):shared_(map_file(path)) {metrics_.valid=1;metrics_.available=shared_!=nullptr;}
    ~Lock(){if(shared_)munmap(shared_,sizeof(Shared));}
    Lock(const Lock&)=delete; Lock& operator=(const Lock&)=delete;
    bool available()const{return shared_!=nullptr;}
    Metrics snapshot()const {
        std::lock_guard<std::mutex> l(metrics_lock_); auto m=metrics_;
        // Expose an ongoing wait/hold too, even if the owner stalls.
        if(m.activity==1) {m.wait_ms=duration(Clock::now()-phase_);m.max_wait_ms=std::max(m.max_wait_ms,m.wait_ms);}
        if(m.activity==2) {m.hold_ms=duration(Clock::now()-phase_);m.max_hold_ms=std::max(m.max_hold_ms,m.hold_ms);}
        return m;
    }
    // Only the synthetic CPU worker calls acquire/release. BLOCKING waits
    // without an application deadline, but checks stop/mode changes every
    // 20ms. TIMED skips the release on a 50ms contention timeout.
    template<class Cancel> bool acquire(std::uint32_t mode, Cancel cancel) {
        if(mode==Off) return true;
        if(!shared_) {std::lock_guard<std::mutex> l(metrics_lock_);increment(metrics_.errors);return false;}
        if(cancel()) return false;
        const auto start=Clock::now();
        int rc=pthread_mutex_trylock(&shared_->mutex);
        if(rc==EBUSY) {
            {std::lock_guard<std::mutex> l(metrics_lock_);increment(metrics_.contentions);metrics_.activity=1;phase_=start;}
            // Single monotonic time budget, not 50ms for each retry.
            const auto deadline=start+std::chrono::milliseconds(kTimeoutMs);
            do {
                if(cancel()) {finish_wait(start,false,false);return false;}
                unsigned slice=kPollMs;
                if(mode==Timed) {
                    const auto left=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();
                    if(left<=0) {finish_wait(start,true,false);return false;}
                    slice=std::min<unsigned>(slice,static_cast<unsigned>(left));
                }
                const auto until=deadline_after(slice);
                rc=pthread_mutex_clocklock(&shared_->mutex,CLOCK_MONOTONIC,&until);
            } while(rc==ETIMEDOUT);
        }
        if(rc==EOWNERDEAD) {
            // No application data are stored in the shared region. Only the
            // synthetic dependency needs recovery after the owner dies.
            if(pthread_mutex_consistent(&shared_->mutex)!=0) {
                pthread_mutex_unlock(&shared_->mutex);finish_wait(start,false,true);return false;
            }
            std::lock_guard<std::mutex> l(metrics_lock_);increment(metrics_.recoveries);
            rc=0;
        }
        if(rc!=0) {finish_wait(start,false,true);return false;}
        if(cancel()) {pthread_mutex_unlock(&shared_->mutex);finish_wait(start,false,false);return false;}
        {std::lock_guard<std::mutex> l(metrics_lock_);record_wait(start);metrics_.activity=2;phase_=Clock::now();}
        return true;
    }
    void release() {
        std::lock_guard<std::mutex> l(metrics_lock_);
        metrics_.hold_ms=duration(Clock::now()-phase_);
        metrics_.max_hold_ms=std::max(metrics_.max_hold_ms,metrics_.hold_ms);
        if(pthread_mutex_unlock(&shared_->mutex)!=0) increment(metrics_.errors);
        metrics_.activity=0;
    }
    class Guard {
    public:
        template<class Cancel> Guard(Lock &lock,std::uint32_t mode,Cancel cancel)
            :lock_(lock),held_(mode!=Off),ok_(lock.acquire(mode,cancel)){}
        ~Guard(){release();}
        Guard(const Guard&)=delete; Guard& operator=(const Guard&)=delete;
        explicit operator bool()const{return ok_;}
        void release(){if(held_&&ok_){lock_.release();held_=false;}}
    private: Lock &lock_;bool held_,ok_;
    };
private:
    void record_wait(Clock::time_point start){metrics_.wait_ms=duration(Clock::now()-start);metrics_.max_wait_ms=std::max(metrics_.max_wait_ms,metrics_.wait_ms);}
    void finish_wait(Clock::time_point start,bool timeout,bool error){std::lock_guard<std::mutex> l(metrics_lock_);record_wait(start);metrics_.activity=0;if(timeout)increment(metrics_.timeouts);if(error)increment(metrics_.errors);}
    Shared *shared_; mutable std::mutex metrics_lock_; Metrics metrics_; Clock::time_point phase_{};
};
} // namespace demo_mutex
