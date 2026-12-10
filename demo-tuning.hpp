#pragma once
#include "controller-protocol.hpp"
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <pthread.h>
#include <sched.h>

// Thread-safe runtime settings for synthetic work only. No process cgroup
// or global scheduler configuration is changed here.
namespace demo_tuning {
struct Values {
    std::uint32_t cpu_ms = 0;
    std::uint32_t ram_mib = 0;
    std::uint32_t mutex = 0;
    std::uint32_t rt_priority = 0;
    std::uint32_t shared_mutex = 0;
};
class Runtime {
public:
    explicit Runtime(Values initial, std::uint32_t max_cpu_ms = 2000)
      : cpu_ms_(initial.cpu_ms), ram_mib_(initial.ram_mib),
        mutex_(initial.mutex), rt_priority_(initial.rt_priority), shared_mutex_(initial.shared_mutex), max_cpu_ms_(max_cpu_ms) {}
    Values read() const {
        return {cpu_ms_.load(), ram_mib_.load(), mutex_.load(), rt_priority_.load(), shared_mutex_.load()};
    }
    controller::Status apply(controller::Knob knob, std::uint32_t value,
                             pthread_t worker, bool allow_rt = false, bool shared_available = false) {
        switch (knob) {
        case controller::Knob::DemoCpu:
            if (value > max_cpu_ms_) return controller::Status::Invalid;
            cpu_ms_.store(value); return controller::Status::Ok;
        case controller::Knob::DemoRam:
            if (value > 1024) return controller::Status::Invalid;
            ram_mib_.store(value); return controller::Status::Ok;
        case controller::Knob::DemoMutex:
            if (value > 1) return controller::Status::Invalid;
            mutex_.store(value); return controller::Status::Ok;
        case controller::Knob::SharedMutex:
            if(value>2) return controller::Status::Invalid;
            if(value && !shared_available) return controller::Status::Unavailable;
            shared_mutex_.store(value);return controller::Status::Ok;
        case controller::Knob::RtPriority: {
            if (value > 5) return controller::Status::Invalid;
            if (value && !allow_rt) return controller::Status::Denied;
            sched_param param{};
            param.sched_priority = static_cast<int>(value);
            if (pthread_setschedparam(worker, value ? SCHED_FIFO : SCHED_OTHER, &param) != 0)
                return controller::Status::Denied;
            rt_priority_.store(value);
            return controller::Status::Ok;
        }
        default: return controller::Status::Unsupported;
        }
    }
    std::uint32_t value(controller::Knob knob) const {
        const auto v = read();
        switch (knob) {
        case controller::Knob::DemoCpu: return v.cpu_ms;
        case controller::Knob::DemoRam: return v.ram_mib;
        case controller::Knob::DemoMutex: return v.mutex;
        case controller::Knob::RtPriority: return v.rt_priority;
        case controller::Knob::SharedMutex: return v.shared_mutex;
        default: return 0xffffffffu;
        }
    }
private:
    std::atomic<std::uint32_t> cpu_ms_, ram_mib_, mutex_, rt_priority_, shared_mutex_;
    const std::uint32_t max_cpu_ms_;
};
inline std::uint32_t to_mib(std::uint64_t bytes) {
    return static_cast<std::uint32_t>(bytes / (1024ULL * 1024ULL));
}
} // namespace demo_tuning
