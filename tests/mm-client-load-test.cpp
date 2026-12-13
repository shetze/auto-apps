#include "mm-client-load.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace mm_client_load;
using namespace std::chrono_literals;

// Always execute the checks, including RPM builds compiled with NDEBUG.
void require(bool condition, const char *what) {
    if (!condition) { std::cerr << what << '\n'; std::exit(EXIT_FAILURE); }
}

template<class Predicate>
bool wait_for(Load &load, Predicate ready, std::chrono::milliseconds timeout = 2500ms) {
    const auto until = std::chrono::steady_clock::now() + timeout;
    do {
        if (ready(load.snapshot())) return true;
        std::this_thread::sleep_for(10ms);
    } while (std::chrono::steady_clock::now() < until);
    return ready(load.snapshot());
}

int main() {
    Load load;
    require(!load.snapshot().active(), "client starts unloaded");
    load.cpu_step(-1);
    load.ram_step(-1);
    require(!load.snapshot().active(), "decrease at zero is a no-op");
    for (unsigned i = 1; i <= 4; ++i) {
        load.cpu_step(1);
        require(load.snapshot().cpu_percent == i * 25, "CPU steps in quarters of one CPU");
    }
    if (allowed_cpus() > 1) {
        load.cpu_step(1);
        require(load.snapshot().cpu_percent == 125, "second CPU worker enabled");
        load.cpu_step(-1);
    }
    CpuSampler cpu;
    cpu.sample();
    std::this_thread::sleep_for(650ms);
    require(cpu.sample() > 0, "busy worker actually consumes process CPU time");

    load.ram_step(1);
    require(load.snapshot().ram_rate_mibs == 16, "RAM grows at initial rate");
    require(wait_for(load, [](const Snapshot &s) { return s.ram_bytes >= 2 * kBlockBytes; }),
            "memory grows without repeated keys, concurrently with CPU load");
    const auto before = load.snapshot().ram_bytes;
    load.ram_step(1);
    require(load.snapshot().ram_rate_mibs == 32, "second key increases growth rate");
    require(wait_for(load, [before](const Snapshot &s) { return s.ram_bytes > before; }),
            "growth continues at higher rate");
    load.ram_step(-1);
    load.ram_step(-1);
    require(load.snapshot().ram_rate_mibs == 0, "zero rate holds memory");
    // At most one allocation already in flight may finish after pause.
    std::this_thread::sleep_for(300ms);
    const auto held = load.snapshot().ram_bytes;
    std::this_thread::sleep_for(400ms);
    require(held > 0 && load.snapshot().ram_bytes == held, "zero rate neither grows nor frees memory");
    load.ram_step(-1);
    load.ram_step(-1);
    require(wait_for(load, [](const Snapshot &s) { return !s.ram_bytes && !s.ram_rate_mibs; }, 5000ms),
            "negative rate unmaps pages and stops at zero");
    require(load.snapshot().cpu_percent == 100, "RAM control leaves CPU load unchanged");
    for (unsigned i = 0; i < 4; ++i) load.cpu_step(-1);
    require(!load.snapshot().active(), "CPU reduced to zero, RAM already released");
    load.cpu_step(1);
    load.ram_step(1);
    require(wait_for(load, [](const Snapshot &s) { return s.ram_bytes > 0; }), "workers can be reused");
    load.stop();
    require(!load.snapshot().active(), "normal stop joins workers and releases memory");
    load.stop(); // idempotent
    std::cout << "client CPU steps, actual CPU time, autonomous RAM growth, hold, release, restart and cleanup: PASS\n";
}
