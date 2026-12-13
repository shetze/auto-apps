#pragma once

// Deliberate, process-local fault injection. No SOME/IP, tuning, cgroup or
// profile interaction. Memory growth has no allocation/headroom ceiling.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstddef>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#include <sched.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>

namespace mm_client_load {
constexpr unsigned kCpuStepPercent = 25; // percent of ONE logical CPU
constexpr int kRamStepMiBs = 16;
constexpr int kMaxRamSteps = 8; // rate ceiling only; not a memory ceiling
constexpr std::size_t kBlockBytes = 4u * 1024u * 1024u;

inline unsigned allowed_cpus() {
    cpu_set_t mask;
    CPU_ZERO(&mask);
    if (sched_getaffinity(0, sizeof(mask), &mask) == 0)
        return std::max(1, CPU_COUNT(&mask));
    const long online = sysconf(_SC_NPROCESSORS_ONLN);
    return online > 0 ? static_cast<unsigned>(online) : 1u;
}

struct Snapshot {
    unsigned cpu_percent = 0;
    int ram_rate_mibs = 0;
    std::uint64_t ram_bytes = 0;
    bool cpu_error = false;
    bool ram_error = false;
    bool active() const {
        return cpu_percent || ram_rate_mibs || ram_bytes || cpu_error || ram_error;
    }
};

// Total process CPU, including the regular UI and middleware threads. One
// logical CPU running continuously is 100%, not 100% of the entire machine.
class CpuSampler {
public:
    int sample() {
        const auto now = Clock::now();
        if (seen_ && now - last_wall_ < std::chrono::milliseconds(500)) return percent_;
        timespec ts{};
        if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return -1;
        const double seconds = static_cast<double>(ts.tv_sec) + ts.tv_nsec / 1e9;
        if (seen_) {
            const double wall = std::chrono::duration<double>(now - last_wall_).count();
            percent_ = static_cast<int>(std::max(0.0, 100.0 * (seconds - last_cpu_) / wall) + 0.5);
        }
        last_cpu_ = seconds; last_wall_ = now; seen_ = true;
        return percent_;
    }
private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point last_wall_{};
    double last_cpu_ = 0;
    int percent_ = -1;
    bool seen_ = false;
};

class Load {
public:
    Load() = default;
    Load(const Load &) = delete;
    Load &operator=(const Load &) = delete;
    ~Load() { stop(); }

    // Called only by the UI thread; never wait for an allocation or a busy loop.
    void cpu_step(int direction) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        unsigned next = cpu_steps_.load();
        if (direction > 0 && next < allowed_cpus() * 4u) ++next;
        if (direction < 0 && next) --next;
        const unsigned needed = (next + 3u) / 4u;
        cpu_error_ = false;
        if (needed > cpu_workers_.size()) {
            try {
                const unsigned index = static_cast<unsigned>(cpu_workers_.size());
                // Reserve before starting a thread; never destroy a joinable
                // temporary if vector storage allocation fails.
                cpu_workers_.reserve(needed);
                cpu_workers_.emplace_back([this,index] { cpu_worker(index); });
            } catch (...) {
                cpu_error_ = true;
                return;
            }
        }
        cpu_steps_.store(next);
        cv_.notify_all();
    }

    void ram_step(int direction) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || !direction) return;
        // Negative rates release already allocated pages; zero holds them.
        int next = std::max(-kMaxRamSteps, std::min(kMaxRamSteps,
                       ram_steps_ + (direction > 0 ? 1 : -1)));
        if (next < 0 && !ram_bytes_ && ram_steps_ <= 0) next = 0;
        ram_error_ = false;
        if (next && !ram_worker_.joinable()) {
            try { ram_worker_ = std::thread([this] { memory_worker(); }); }
            catch (...) { ram_error_ = true; return; }
        }
        ram_steps_ = next;
        cv_.notify_all();
    }

    Snapshot snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        Snapshot s;
        s.cpu_percent = cpu_steps_.load() * kCpuStepPercent;
        s.ram_rate_mibs = ram_steps_ * kRamStepMiBs;
        s.ram_bytes = ram_bytes_;
        s.cpu_error = cpu_error_;
        s.ram_error = ram_error_;
        return s;
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_.store(true);
            cpu_steps_.store(0);
            ram_steps_ = 0;
            cpu_error_ = ram_error_ = false;
            cv_.notify_all();
        }
        for (auto &worker : cpu_workers_) if (worker.joinable()) worker.join();
        if (ram_worker_.joinable()) ram_worker_.join();
    }

private:
    using Clock = std::chrono::steady_clock;
    unsigned duty(unsigned index) const {
        const unsigned steps = cpu_steps_.load(std::memory_order_relaxed);
        const unsigned base = index * 4u;
        return steps > base ? std::min(4u, steps - base) : 0u;
    }

    void cpu_worker(unsigned index) {
        volatile std::uint64_t work = index + 1u;
        const auto period = std::chrono::milliseconds(40);
        while (!stopping_.load(std::memory_order_relaxed)) {
            const unsigned level = duty(index);
            if (!level) {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [&] { return stopping_ || duty(index) != 0; });
                continue;
            }
            const auto start = Clock::now();
            const auto until = start + period * level / 4u;
            // Actual CPU instructions, not a spin on the UI or a synthetic
            // service budget. Wall-clock duty is best effort under contention.
            do {
                for (unsigned i = 0; i < 1024; ++i)
                    work = work * 6364136223846793005ULL + 1ULL;
            } while (!stopping_.load(std::memory_order_relaxed) && duty(index) == level &&
                     Clock::now() < until);
            if (level < 4u) {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait_until(lock, start + period, [&] { return stopping_ || duty(index) != level; });
            }
        }
    }

    struct Unmap {
        void operator()(void *p) const { if (p) munmap(p, kBlockBytes); }
    };
    using Block = std::unique_ptr<void, Unmap>;

    void memory_worker() {
        std::vector<Block> blocks;
        const long page = sysconf(_SC_PAGESIZE);
        const auto page_bytes = static_cast<std::size_t>(page > 0 ? page : 4096);
        std::unique_lock<std::mutex> lock(mutex_);
        while (!stopping_) {
            cv_.wait(lock, [&] { return stopping_ || ram_steps_ != 0; });
            if (stopping_) break;
            const int rate = ram_steps_;
            const unsigned magnitude = static_cast<unsigned>(rate > 0 ? rate : -rate);
            // One 4 MiB block per 250/level milliseconds. No catch-up burst.
            const auto next = Clock::now() + std::chrono::microseconds(250000 / magnitude);
            lock.unlock();
            bool failed = false;
            if (rate > 0) {
                void *p = mmap(nullptr, kBlockBytes, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (p == MAP_FAILED) failed = true;
                else {
                    Block block(p);
                    // Fault in real writable pages (not lazy virtual memory).
                    auto *bytes = static_cast<volatile unsigned char *>(p);
                    for (std::size_t i = 0; i < kBlockBytes; i += page_bytes) bytes[i] = 0xa5;
                    try { blocks.emplace_back(std::move(block)); }
                    catch (...) { failed = true; }
                }
            } else if (!blocks.empty()) {
                blocks.pop_back(); // munmap releases pages, unlike malloc caches
            }
            lock.lock();
            ram_bytes_ = static_cast<std::uint64_t>(blocks.size()) * kBlockBytes;
            if (failed) {
                // ENOMEM/allocator failure is NOT an observed OOM kill. Do
                // not fake one, retry in a hot loop, or drop existing blocks.
                ram_error_ = true;
                ram_steps_ = 0;
            } else if (!ram_bytes_ && ram_steps_ < 0) {
                ram_steps_ = 0;
            }
            cv_.wait_until(lock, next, [&] { return stopping_ || ram_steps_ != rate; });
        }
        lock.unlock();
        blocks.clear();
        lock.lock();
        ram_bytes_ = 0;
    }

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic<bool> stopping_{false};
    std::atomic<unsigned> cpu_steps_{0};
    int ram_steps_ = 0;
    std::uint64_t ram_bytes_ = 0;
    bool cpu_error_ = false, ram_error_ = false;
    std::vector<std::thread> cpu_workers_;
    std::thread ram_worker_;
};
} // namespace mm_client_load
