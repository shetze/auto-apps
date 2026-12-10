// Real MAP_SHARED + robust POSIX mutex across separately mapped processes.
#include "demo-shared-mutex.hpp"
#include "demo-health.hpp"
#include <cassert>
#include <iostream>
#include <sys/wait.h>
#include <thread>
#include <atomic>
using namespace demo_mutex;
using namespace std::chrono;
static void signal_fd(int fd) {char c='x';assert(write(fd,&c,1)==1);}
static void wait_fd(int fd) {char c;assert(read(fd,&c,1)==1);}
static void reap(pid_t pid) {int status=0;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);}
int main() {
    char dir[]="/tmp/auto-apps-shared-XXXXXX";assert(mkdtemp(dir));
    auto path=std::string(dir)+"/mutex";
    auto no_cancel=[] {return false;};
    Lock missing(path.c_str());assert(!missing.available());
    {Lock::Guard g(missing,Off,no_cancel);assert(g);}
    {Lock::Guard g(missing,Timed,no_cancel);assert(!g);}
    assert(missing.snapshot().errors==1);
    assert(initialize(path.c_str()));
    struct stat before{},after{};assert(stat(path.c_str(),&before)==0);
    Lock parent(path.c_str());assert(parent.available());
    int ready[2],finish[2];assert(pipe(ready)==0&&pipe(finish)==0);
    pid_t pid=fork();assert(pid>=0);
    if(pid==0) {
        close(ready[0]);close(finish[1]);
        Lock child(path.c_str());assert(child.available());
        {Lock::Guard g(child,Blocking,no_cancel);assert(g);signal_fd(ready[1]);wait_fd(finish[0]);}
        _exit(0);
    }
    close(ready[1]);close(finish[0]);wait_fd(ready[0]);close(ready[0]);
    // Reinitializing must not reset a lock held by another process.
    assert(initialize(path.c_str())&&stat(path.c_str(),&after)==0&&before.st_ino==after.st_ino);
    {Lock::Guard g(parent,Off,no_cancel);assert(g);}
    auto start=Clock::now();
    {Lock::Guard g(parent,Timed,no_cancel);assert(!g);}
    assert(demo_mutex::duration(Clock::now()-start)>=kTimeoutMs-3);
    auto m=parent.snapshot();assert(m.timeouts==1&&m.contentions==1&&m.max_wait_ms>=kTimeoutMs-3);
    // BLOCKING waits without consuming a busy loop, and can be cancelled by OFF/stop.
    start=Clock::now();
    {Lock::Guard g(parent,Blocking,[&]{return Clock::now()-start>=milliseconds(60);});assert(!g);}
    assert(parent.snapshot().timeouts==1&&parent.snapshot().contentions==2);
    // Observe the wait while it is still ongoing, then let the child release.
    std::atomic<bool> got{false};
    std::thread waiter([&]{Lock::Guard g(parent,Blocking,no_cancel);assert(g);got=true;});
    auto limit=Clock::now()+seconds(5);
    while(parent.snapshot().activity!=1 && Clock::now()<limit) std::this_thread::sleep_for(milliseconds(1));
    assert(parent.snapshot().activity==1&&!got);
    signal_fd(finish[1]);close(finish[1]);waiter.join();reap(pid);assert(got);
    assert(parent.snapshot().contentions==3 && parent.snapshot().activity==0);
    // An abruptly exiting owner is recovered, not silently deadlocked.
    pid=fork();assert(pid>=0);
    if(pid==0) {Lock child(path.c_str());Lock::Guard g(child,Blocking,no_cancel);assert(g);_exit(0);}
    reap(pid);
    {Lock::Guard g(parent,Blocking,no_cancel);assert(g);assert(parent.snapshot().activity==2);std::this_thread::sleep_for(milliseconds(5));}
    m=parent.snapshot();assert(m.recoveries==1&&m.errors==0&&m.max_hold_ms>=4);
    {Lock::Guard g(parent,Timed,no_cancel);assert(g);}
    // Telemetry versioning and malformed extension rejection.
    demo_health::Message h;h.window_valid=true;h.cpu_period_ms=100;h.cycle_deadline_ms=100;h.shared_mutex=m;
    auto bytes=demo_health::encode(h);demo_health::Message decoded;
    assert(bytes.size()==demo_health::kMutexPayloadSize&&demo_health::decode(bytes.data(),bytes.size(),decoded));
    assert(decoded.shared_mutex.recoveries==1&&decoded.shared_mutex.timeouts==1);
    bytes[demo_health::kWindowPayloadSize+3]=2;assert(!demo_health::decode(bytes.data(),bytes.size(),decoded));
    h.shared_mutex={};bytes=demo_health::encode(h);
    assert(bytes.size()==demo_health::kWindowPayloadSize&&demo_health::decode(bytes.data(),bytes.size(),decoded)&&!decoded.shared_mutex.valid);
    unlink(path.c_str());rmdir(dir);
    std::cout<<"Shared mutex: cross-process exclusion, timeout, cancellation, recovery, telemetry passed\n";
}
