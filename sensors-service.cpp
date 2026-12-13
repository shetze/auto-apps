#include "sensors-activation.hpp"
#include "sensors-health.hpp"
#include "demo-tuning.hpp"
#include "demo-profiles.hpp"
#include "engine-memory.hpp"
#include "sensors-simulation.hpp"
#include "services.hpp"
#include "vsomeip-identity.hpp"

#include <vsomeip/vsomeip.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

namespace {

std::uint64_t worker_cpu_ns() {
    timespec value{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) != 0)
        return 0;
    return static_cast<std::uint64_t>(value.tv_sec) * 1000000000ULL +
           static_cast<std::uint64_t>(value.tv_nsec);
}

void cpu_demo_work(std::uint32_t budget_ms) {
    const auto started = worker_cpu_ns();
    volatile std::uint64_t value = 0x1234;
    while (worker_cpu_ns() - started <
           static_cast<std::uint64_t>(budget_ms) * 1000000ULL) {
        for (unsigned i=0; i<2048; ++i)
            value = (value * 1664525u + 1013904223u) ^ (value >> 7);
    }
}

const char *status_name(sensors::CameraState state) {
    switch (state) {
    case sensors::CameraState::Active: return "ACTIVE";
    case sensors::CameraState::Inactive: return "INACTIVE";
    case sensors::CameraState::Fault: return "UNAVAILABLE (no fresh engine motion)";
    case sensors::CameraState::Unknown: return "UNKNOWN";
    }
    return "UNKNOWN";
}

class SensorsService {
public:
    SensorsService()
        : app_(vsomeip::runtime::get()->create_application("Sensors")),
          tuning_({demo_profiles::active().get(controller::Target::Sensors,controller::Knob::DemoCpu),
                   demo_profiles::active().get(controller::Target::Sensors,controller::Knob::DemoRam),
                   demo_profiles::active().get(controller::Target::Sensors,controller::Knob::DemoMutex),0},300) {
        const auto &profile=demo_profiles::active();
        config_.width=profile.camera_width;
        config_.height=profile.camera_height;
        config_.fps=profile.camera_fps;
    }

    bool init() {
        if (!app_ || !vsomeip_identity::init(app_, SENSORS_SERVICE_ID))
            return false;
        app_->register_state_handler([this](vsomeip::state_type_e state) {
            std::lock_guard<std::mutex> lock(mutex_);
            registered_.store(state == vsomeip::state_type_e::ST_REGISTERED);
            if (!registered_.load()) { activation_.engine_availability(false); engine_online_=motion_seen_=false; }
            std::cout << "SENSORS: SOME/IP "
                      << (registered_.load() ? "registered" : "deregistered") << std::endl;
            changed_ = true;
            cv_.notify_one();
        });
        app_->register_message_handler(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID,
                DEMO_TUNE_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &message) {
                    controller::Command cmd;
                    auto payload = message->get_payload();
                    if (!payload || !controller::decode(payload->get_data(),
                            payload->get_length(), cmd) ||
                            cmd.target != controller::Target::Sensors) return;
                    if (message->get_client() != CONTROLLER_SERVICE_ID) {
                        vsomeip_identity::denied("SENSORS", message->get_client(), CONTROLLER_SERVICE_ID);
                        cmd.status = controller::Status::Denied;
                    } else if (cmd.status == controller::Status::Unknown) {
                        cmd.value = cmd.knob==controller::Knob::SharedMutex?0xffffffffu:tuning_.value(cmd.knob);
                        cmd.status = cmd.value == 0xffffffffu
                            ? controller::Status::Unsupported : controller::Status::Ok;
                    } else if (cmd.status == controller::Status::Pending) {
                        cmd.status = controller::valid(cmd) &&
                                     (cmd.knob != controller::Knob::DemoCpu || cmd.value <= 300)
                            ? tuning_.apply(cmd.knob, cmd.value, worker_.native_handle(),
                                false)
                            : controller::Status::Invalid;
                        cv_.notify_all();
                    } else return;
                    auto reply = vsomeip::runtime::get()->create_response(message);
                    auto bytes = vsomeip::runtime::get()->create_payload();
                    bytes->set_data(controller::encode(cmd));
                    reply->set_payload(bytes);
                    app_->send(reply);
                });
        app_->register_availability_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                [this](vsomeip::service_t, vsomeip::instance_t, bool available) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    activation_.engine_availability(available); engine_online_=available; if(!available) motion_seen_=false;
                    changed_ = true;
                    cv_.notify_one();
                });
        app_->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                ENGINE_MOTION_EVENT_ID,
                [this](const std::shared_ptr<vsomeip::message> &message) {
                    const auto payload = message->get_payload();
                    drive::Motion motion;
                    if (!payload || !drive::decode_motion(payload->get_data(),payload->get_length(),motion)) return;
                    std::lock_guard<std::mutex> lock(mutex_);
                    if(!engine_online_ || (motion_seen_ && !drive::newer(motion.sequence,motion_.sequence))) return;
                    motion_=motion; motion_at_=drive::Lease::Clock::now(); motion_seen_=true;
                    activation_.engine_motion(motion);
                    changed_ = true;
                    cv_.notify_one();
                });
        app_->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                ENGINE_MOTION_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{ENGINE_MOTION_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_FIELD);
        app_->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
        app_->request_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);

        // TCP / RT_RELIABLE for the ~6 KiB 100x30 camera frames, rather than
        // relying on IP fragmentation of large UDP events. Ultrasonic/status
        // use independent groups so consumers can subscribe separately.
        offer_sensor_event(SENSORS_CAMERA_FRAME_EVENT_ID, SENSORS_CAMERA_EVENTGROUP_ID);
        offer_sensor_event(SENSORS_ULTRASONIC_EVENT_ID, SENSORS_ULTRASONIC_EVENTGROUP_ID);
        offer_sensor_event(SENSORS_CAMERA_STATUS_EVENT_ID, SENSORS_CAMERA_STATUS_EVENTGROUP_ID);
        offer_sensor_event(SENSORS_HEALTH_EVENT_ID, SENSORS_HEALTH_EVENTGROUP_ID);
        offer_sensor_event(SENSORS_REAR_RANGE_EVENT_ID,SENSORS_REAR_RANGE_EVENTGROUP_ID);
        return true;
    }

    void start() {
        worker_ = std::thread([this] { publish_loop(); });
        app_->start();
        running_.store(false);
        cv_.notify_all();
        if (worker_.joinable())
            worker_.join();
    }

    void stop() {
        if (!running_.exchange(false))
            return;
        cv_.notify_all();
        app_->stop();
    }

private:
    void offer_sensor_event(vsomeip::event_t event, vsomeip::eventgroup_t group) {
        app_->offer_event(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID, event,
                std::set<vsomeip::eventgroup_t>{group},
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_RELIABLE);
    }

    void notify(vsomeip::event_t event, const sensors::Bytes &bytes) {
        if (bytes.empty() || !running_.load() || !registered_.load())
            return;
        auto payload = vsomeip::runtime::get()->create_payload();
        payload->set_data(bytes);
        app_->notify(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID, event, payload);
    }

    void publish_loop() {
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono;
        std::unique_lock<std::mutex> lock(mutex_);
        // Local simulation and health work must start even without a router.
        if (!running_.load())
            return;
        lock.unlock();
        app_->offer_service(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID);
        std::cout << "SENSORS: Simulated camera " << config_.width << 'x' << config_.height
                  << " @ " << config_.fps << " fps; 4 rear ultrasonic sensors" << std::endl;
        lock.lock();

        std::uint32_t last_epoch = ~std::uint32_t{0};
        std::uint32_t status_sequence = 0;
        std::uint32_t frame_sequence = 0;
        std::uint32_t ultrasonic_sequence = 0;
        std::uint32_t last_range_motion=0;
        Clock::time_point next_status{};
        Clock::time_point next_health = Clock::now() + seconds(1);
        sensors_health::Tracker health_tracker(Clock::now(), worker_cpu_ns());
        engine_demo::demo_ram_buffer working_set;
        std::uint32_t prior_ram_mib = 0;
        bool ram_failed = false;
        Clock::time_point next_demo = Clock::now();
        sensors::Bytes frame_bytes; // retain the actual buffer across ticks
        Clock::time_point next_frame{};
        Clock::time_point next_ultrasonic{};
        const auto frame_period = nanoseconds(1000000000LL / config_.fps);

        while (running_.load()) {
            const auto settings = tuning_.read();
            if (settings.ram_mib != prior_ram_mib) {
                const auto bytes = std::uint64_t(settings.ram_mib) * 1024ULL * 1024ULL;
                std::string reason; std::uint64_t partial = 0;
                lock.unlock();
                const bool ok = working_set.acquire(bytes, reason, partial);
                lock.lock();
                prior_ram_mib = settings.ram_mib;
                ram_failed = !ok;
                if (!ok) std::cerr << "SENSORS: demo RAM unavailable: " << reason << '\n';
            }
            const auto now = Clock::now();
            const bool fresh=engine_online_ && motion_seen_ && now-motion_at_<=parking::kFresh;
            if(!fresh) { activation_.stale(); last_range_motion=0; }
            const auto distance=parking::distance(motion_);
            const auto epoch = activation_.epoch();
            const auto state = activation_.state();
            if (last_epoch != epoch) {
                last_epoch = epoch;
                next_status = next_frame = next_ultrasonic = now;
                frame_sequence = ultrasonic_sequence = 0;
                std::cout << "SENSORS: Camera " << status_name(state)
                          << " (epoch " << epoch << ")\n";
            }
            sensors::Bytes status_bytes, ultrasonic_bytes, health_bytes, rear_bytes;
            if(fresh && motion_.sequence!=last_range_motion) {
                rear_bytes=parking::encode(parking::sample(motion_)); last_range_motion=motion_.sequence;
            }
            frame_bytes.clear(); // keep capacity for the next encoded frame
            const auto frame_started = Clock::now();
            if (now >= next_status) {
                status_bytes = sensors::encode(sensors::CameraStatus{
                        state, epoch, ++status_sequence});
                next_status = now + seconds(1); // explicit field heartbeat
            }
            if (state == sensors::CameraState::Active) {
                if (now >= next_frame) {
                    frame_bytes = sensors::encode(sensors::simulate_camera(
                            config_, distance, epoch, ++frame_sequence));
                    next_frame = now + frame_period;
                }
                if (now >= next_ultrasonic) {
                    ultrasonic_bytes = sensors::encode(sensors::simulate_ultrasonic(
                            distance, epoch, ++ultrasonic_sequence));
                    next_ultrasonic = now + milliseconds(200); // 5 Hz
                }
            }
            if (now >= next_health) {
                auto health = health_tracker.sample(now, worker_cpu_ns(),
                        frame_bytes.capacity() + std::uint64_t(prior_ram_mib) * 1024ULL * 1024ULL);
                health.ram_requested_bytes =
                        std::uint64_t(settings.ram_mib) * 1024ULL * 1024ULL;
                health.ram_allocated_bytes = frame_bytes.capacity() +
                        (ram_failed ? 0 : health.ram_requested_bytes);
                health.ram = ram_failed ? demo_health::Level::Failed : demo_health::Level::Normal;
                health_bytes = demo_health::encode(health);
                next_health = now + seconds(1);
            }
            auto deadline = std::min(next_status, next_health);
            if(fresh) deadline=std::min(deadline,motion_at_+parking::kFresh+milliseconds(1));
            if (state == sensors::CameraState::Active)
                deadline = std::min(deadline, std::min(next_frame, next_ultrasonic));
            changed_ = false;
            lock.unlock();
            // Publish the state first so clients know the epoch before frames.
            notify(SENSORS_REAR_RANGE_EVENT_ID,rear_bytes);
            notify(SENSORS_CAMERA_STATUS_EVENT_ID, status_bytes);
            notify(SENSORS_CAMERA_FRAME_EVENT_ID, frame_bytes);
            notify(SENSORS_ULTRASONIC_EVENT_ID, ultrasonic_bytes);
            notify(SENSORS_HEALTH_EVENT_ID, health_bytes);
            if (!frame_bytes.empty())
                health_tracker.frame_finished(Clock::now() - frame_started, frame_period);
            lock.lock();
            if (settings.cpu_ms > 0 && Clock::now() >= next_demo) {
                // Spread the configured milliseconds per second over four
                // 250ms slices; this is still a synthetic, non-real-time load.
                if (!settings.mutex) lock.unlock();
                cpu_demo_work(std::min<std::uint32_t>(settings.cpu_ms, 300) / 4);
                if (!settings.mutex) lock.lock();
                next_demo = Clock::now() + milliseconds(250);
            }
            if (settings.cpu_ms) deadline = std::min(deadline, next_demo);
            cv_.wait_until(lock, deadline,
                    [this] { return changed_ || !running_.load(); });
        }
        lock.unlock();
        app_->stop_offer_service(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID);
        app_->unsubscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
        app_->release_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID);
        app_->release_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
    }

    std::shared_ptr<vsomeip::application> app_;
    demo_tuning::Runtime tuning_;
    sensors::SimulationConfig config_;
    sensors::Activation activation_;
    drive::Motion motion_;
    drive::Lease::Time motion_at_{};
    bool engine_online_=false,motion_seen_=false;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic<bool> running_{true};
    std::thread worker_;
    std::atomic<bool> registered_{false};
    bool changed_ = false;
};

std::atomic<bool> stop_requested{false};
void handle_signal(int) {
    stop_requested.store(true);
}

} // namespace

int main() {
    SensorsService service;
    if (!service.init()) {
        std::cerr << "SENSORS: Failed to initialize vsomeip\n";
        return EXIT_FAILURE;
    }
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);
    std::thread signal_watcher([&] {
        while (!stop_requested.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        service.stop();
    });
    service.start();
    stop_requested.store(true);
    signal_watcher.join();
    return EXIT_SUCCESS;
}
