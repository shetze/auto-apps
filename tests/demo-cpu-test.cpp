#include "demo-cpu.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace demo_cpu;
using namespace std::chrono_literals;
int main() {
    const Time t = Time{} + 100s;
    Window w({100,100},t);
    auto s=measure(t,t,t+25ms,25000000,25,100,0);
    assert(s.work_off_ms==0 && s.work_overrun_ms==0 && s.cycle_overrun_ms==0);
    w.record(s,t+25ms);
    demo_health::Message h;
    w.take(h,t+100ms,true);
    assert(h.cpu==demo_health::Level::Normal && h.cpu_share_centi_percent==2500);
    assert(h.cpu_wall_ms==25 && h.cpu_off_ms==0 && h.runqueue_ms==0);
    assert(h.cpu_samples==1 && h.window_ms==100 && h.window_sequence==1);
    s=measure(t+100ms,t+120ms,t+210ms,25000000,25,100,55);
    assert(s.work_overrun_ms==52.5 && s.cycle_overrun_ms==10 && s.release_late_ms==20);
    w.record(s,t+210ms);
    w.record(measure(t+200ms,t+211ms,t+236ms,25000000,25,100,5),t+236ms);
    w.skipped(2,t+236ms);
    w.take(h,t+300ms,true);
    assert(h.cpu_samples==2 && h.work_misses==1 && h.cpu_deadline_misses==1);
    assert(h.cycle_misses==1 && h.cycle_misses_total==1 && h.skipped_releases==2 && h.skipped_total==2);
    assert(h.cpu_overrun_ms==53 && h.max_cycle_overrun_ms==10 && h.runqueue_ms==60 && h.max_runqueue_ms==55);
    assert(h.max_work_off_ms==65 && h.max_release_late_ms==20 && h.cpu_off_ms==65);
    assert(h.cpu==demo_health::Level::Degraded);
    auto bytes=demo_health::encode(h); demo_health::Message decoded;
    assert(demo_health::decode(bytes.data(),bytes.size(),decoded));
    assert(decoded.window_valid && decoded.window_sequence==2 && decoded.max_release_late_ms==20);
    assert(decoded.runqueue_ms==60 && decoded.skipped_total==2);
    w.take(h,t+400ms,false);
    assert(h.cpu==demo_health::Level::Normal && !h.cpu_active && h.cpu_deadline_misses==1 && h.cpu_samples==0);
    w.record(measure(t+400ms,t+400ms,t+425ms,25000000,25,100),t+425ms);
    w.take(h,t+500ms,true);
    assert(h.cpu==demo_health::Level::Normal && h.runqueue_ms==demo_health::kUnknown);
    Time release=t;
    assert(advance_release(release,t+25ms,100ms)==0 && release==t+100ms);
    assert(skip_before(release,t+351ms,100ms)==2 && release==t+300ms);
    assert(advance_release(release,t+401ms,100ms)==0 && release==t+400ms);
    std::cout << "fixed releases, duty cycle, aggregation, independent deadlines, disable/re-enable, ATH1 wire: PASS\n";
}
