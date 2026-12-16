#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <csignal>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <cstdlib>
#include <condition_variable>
#include <thread>
#include <chrono>
#include <unistd.h>

using namespace std::literals::chrono_literals;

#include <vsomeip/vsomeip.hpp>

#include "services.hpp"
#include "vsomeip-identity.hpp"
#include "radio-stations.hpp"
#include "mm-demo-health.hpp"
#include "demo-modes.hpp"
#include "drive-protocol.hpp"
#include "demo-tuning.hpp"
#include "demo-profiles.hpp"
#include "demo-cpu.hpp"
#include "demo-shared-mutex.hpp"
#include "mm-video-server.hpp"
#include "mm-slide-server.hpp"

namespace {

constexpr std::uint64_t demo_ram_headroom_bytes = 256ULL * 1024ULL * 1024ULL;
constexpr std::size_t demo_ram_chunk_bytes = 16ULL * 1024ULL * 1024ULL;

// Linux can overcommit virtual memory: a successful new[] does not prove that
// physical pages are available. Check both host MemAvailable and cgroup v2
// headroom before each chunk is allocated and its pages are written.
// These checks are best-effort, not an atomic guarantee against the OOM killer.
bool demo_read_number(const char *path, std::uint64_t &result) {
    std::ifstream input(path);
    std::string value;
    if (!(input >> value) || value == "max" || value.empty())
        return false;
    for (const char c : value) {
        if (c < '0' || c > '9')
            return false;
    }
    try {
        result = std::stoull(value);
    } catch (const std::exception &) {
        return false;
    }
    return true;
}

bool demo_host_available(std::uint64_t &bytes) {
    std::ifstream input("/proc/meminfo");
    std::string line;
    while (std::getline(input, line)) {
        if (line.compare(0, 13, "MemAvailable:") != 0)
            continue;
        std::istringstream text(line.substr(13));
        std::uint64_t available_kib = 0;
        if (!(text >> available_kib)
                || available_kib > std::numeric_limits<std::uint64_t>::max() / 1024ULL)
            return false;
        bytes = available_kib * 1024ULL;
        return true;
    }
    return false;
}

// Never intentionally consume the final 256 MiB of reported available memory.
// Cgroup limits are checked when a finite memory.max is visible. When no
// limit is exposed, the host estimate is the available fallback.
bool demo_ram_has_capacity(std::uint64_t next_chunk_bytes, std::string &reason) {
    if (next_chunk_bytes > std::numeric_limits<std::uint64_t>::max()
                           - demo_ram_headroom_bytes) {
        reason = "requested chunk exceeds supported size";
        return false;
    }
    const std::uint64_t needed = next_chunk_bytes + demo_ram_headroom_bytes;
    std::uint64_t host_bytes = 0;
    const bool host_known = demo_host_available(host_bytes);
    if (host_known && host_bytes < needed) {
        reason = "host MemAvailable below required headroom";
        return false;
    }
    std::uint64_t limit = 0;
    std::uint64_t current = 0;
    bool cgroup_known = demo_read_number("/sys/fs/cgroup/memory.max", limit)
            && demo_read_number("/sys/fs/cgroup/memory.current", current);
    if (!cgroup_known) {
        // Older distributions may still use cgroup v1 memory accounting.
        cgroup_known = demo_read_number(
                "/sys/fs/cgroup/memory/memory.limit_in_bytes", limit)
                && demo_read_number(
                "/sys/fs/cgroup/memory/memory.usage_in_bytes", current);
        // Some v1 implementations encode "no limit" with a huge number.
        if (limit >= (1ULL << 60))
            cgroup_known = false;
    }
    if (cgroup_known && (current >= limit || limit - current < needed)) {
        reason = "cgroup memory.max headroom exhausted";
        return false;
    }
    // Without either capacity estimate the OOM risk cannot be bounded.
    if (!host_known && !cgroup_known) {
        reason = "memory availability could not be determined";
        return false;
    }
    return true;
}

// Keep one committed working set for the lifetime of a song. Release the
// previous song's pages before acquiring the next working set. Every system
// page is touched, otherwise Linux overcommit could leave an 8G buffer with
// almost no physical memory footprint.
class demo_ram_buffer {
public:
    void release() {
        chunks_.clear();
        allocated_bytes_ = 0;
    }

    std::uint64_t allocated_bytes() const {
        return allocated_bytes_;
    }

    bool acquire(std::uint64_t requested, std::string &reason,
                 std::uint64_t &bytes_before_rollback) {
        release();
        bytes_before_rollback = 0;
        if (requested == 0)
            return true;
        // Fail before consuming host memory when the full request is already
        // larger than the reported capacity. Repeat the check per chunk to
        // account for other workloads consuming RAM during allocation.
        if (!demo_ram_has_capacity(requested, reason))
            return false;

        const long configured_page_size = sysconf(_SC_PAGESIZE);
        const std::size_t page_size = configured_page_size > 0
                ? static_cast<std::size_t>(configured_page_size) : 4096;
        try {
            while (allocated_bytes_ < requested) {
                const std::size_t chunk_size = static_cast<std::size_t>(
                        std::min<std::uint64_t>(requested - allocated_bytes_,
                                                 demo_ram_chunk_bytes));
                if (!demo_ram_has_capacity(chunk_size, reason))
                    break;

                std::unique_ptr<std::uint8_t[]> chunk(
                        new (std::nothrow) std::uint8_t[chunk_size]);
                if (!chunk) {
                    reason = "allocation returned nullptr";
                    break;
                }
                volatile std::uint8_t *const pages = chunk.get();
                for (std::size_t offset = 0; offset < chunk_size; offset += page_size)
                    pages[offset] = 0xA5;
                pages[chunk_size - 1] = 0xA5;

                chunks_.push_back(std::move(chunk));
                allocated_bytes_ += chunk_size;
            }
        } catch (const std::bad_alloc &) {
            reason = "allocation failed (std::bad_alloc)";
        }

        if (allocated_bytes_ == requested)
            return true;

        bytes_before_rollback = allocated_bytes_;
        release();
        return false;
    }

private:
    std::vector<std::unique_ptr<std::uint8_t[]>> chunks_;
    std::uint64_t allocated_bytes_ = 0;
};

// Keep the RAM warning visible for at least 15 seconds after the most recent
// allocation failure. A successful allocation only clears the outstanding
// failure; it cannot shorten the display hold. A new failure restarts the hold.
class demo_ram_warning_state {
public:
    using clock = std::chrono::steady_clock;

    void record_failure(clock::time_point now) {
        allocation_failed_ = true;
        visible_until_ = now + std::chrono::seconds(15);
        last_failure_at_ = now;
    }

    void clear_allocation_failure() {
        allocation_failed_ = false;
    }

    bool active(clock::time_point now) const {
        return allocation_failed_ || now < visible_until_;
    }

    clock::time_point last_failure_at() const {
        return last_failure_at_;
    }

private:
    bool allocation_failed_ = false;
    clock::time_point visible_until_{};
    clock::time_point last_failure_at_{};
};

// This is a synthetic display fault, not a detection of real network corruption.
// Allow 10% plus 10 ms of scheduling overhead before reporting a missed budget.
// The number of inserted symbols rises gradually with the wall-clock overrun.
unsigned demo_garbage_level(double cpu_ms, std::chrono::steady_clock::duration elapsed) {
    if (cpu_ms == 0)
        return 0;

    const double wall_ms = std::chrono::duration<double, std::milli>(elapsed).count();
    const double tolerance_ms = cpu_ms * 0.10 + 10.0;
    const double late_ms = wall_ms - cpu_ms - tolerance_ms;
    if (late_ms <= 0.0)
        return 0;

    const double relative_delay = late_ms / cpu_ms;
    const double scaled = 12.0 * relative_delay / (relative_delay + 1.5);
    return std::min(12u, 1u + static_cast<unsigned>(scaled));
}

// Insert ANSI-colored garbage at UTF-8 character boundaries. The payload is
// capped below 256 bytes because the demo's existing string serializer uses
// an 8-bit loop counter. Plain metadata remains unchanged when level is zero.
std::string demo_corrupt_text(const std::string &original, unsigned level, unsigned seed) {
    if (level == 0 || original.empty())
        return original;

    constexpr std::size_t max_payload_bytes = 240;
    constexpr std::size_t bytes_per_symbol = 12; // ANSI color + ASCII symbol + reset
    if (original.size() >= max_payload_bytes)
        return original;

    const std::size_t count = std::min<std::size_t>(
            level, (max_payload_bytes - original.size()) / bytes_per_symbol);
    if (count == 0)
        return original;

    const char *const colors[] = {"\x1b[1;31m", "\x1b[1;35m", "\x1b[1;33m"};
    const char symbols[] = {'#', '@', '%', '&', '?', '!', '*', '~'};
    const char *const reset = "\x1b[0m";

    // Collect ends of UTF-8 code points to avoid inserting escape sequences
    // in the middle of a multibyte character.
    std::vector<std::size_t> boundaries;
    for (std::size_t pos = 0; pos < original.size();) {
        ++pos;
        while (pos < original.size()
                && (static_cast<unsigned char>(original[pos]) & 0xc0) == 0x80)
            ++pos;
        boundaries.push_back(pos);
    }

    std::string result;
    result.reserve(original.size() + count * bytes_per_symbol);
    std::size_t previous = 0;
    std::size_t inserted = 0;
    for (std::size_t i = 0; i < boundaries.size(); ++i) {
        result.append(original, previous, boundaries[i] - previous);
        previous = boundaries[i];

        // Distribute the extra characters across the full title/artist.
        while (inserted < count
                && 1 + inserted * boundaries.size() / count == i + 1) {
            result += colors[(seed + static_cast<unsigned>(inserted)) % 3];
            result += symbols[(seed + static_cast<unsigned>(inserted)) % sizeof(symbols)];
            result += reset;
            ++inserted;
        }
    }
    return result;
}

} // namespace

class radio_service {
public:
    radio_service() :
            app(vsomeip::runtime::get()->create_application("Multimedia")),
            main_running(true),
            is_offered(false),
            engine_available(false),
            verbose(false),
            volume_policy_(50),
            next_radio_station(0),
            next_playing(false),
            cpu_config_{demo_profiles::active().multimedia_period,demo_profiles::active().multimedia_deadline},
            tuning_({demo_profiles::active().get(controller::Target::Multimedia,controller::Knob::DemoCpu),
                     demo_profiles::active().get(controller::Target::Multimedia,controller::Knob::DemoRam),
                     demo_profiles::active().get(controller::Target::Multimedia,controller::Knob::DemoMutex),0,
                     demo_profiles::active().get(controller::Target::Multimedia,controller::Knob::SharedMutex)},cpu_config_.period_ms),
            cpu_window_(cpu_config_) {
    }

    bool init() {
        if(!shared_mutex_.available()) {
            std::cerr << "RADIO: shared mutex mapping unavailable" << std::endl;
            if(tuning_.read().shared_mutex) return false;
        }
        std::lock_guard<std::mutex> its_lock(main_mutex);

        if (!vsomeip_identity::init(app, RADIO_SERVICE_ID)) {
            std::cerr << "Couldn't initialize application" << std::endl;
            return false;
        }

        app->register_message_handler(
                RADIO_SERVICE_ID, RADIO_INSTANCE_ID, DEMO_TUNE_METHOD_ID,
                std::bind(&radio_service::on_tune, this, std::placeholders::_1));
        app->register_message_handler(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_SET_PLAYING_METHOD_ID,
                std::bind(&radio_service::on_message_set_playing, this,
                          std::placeholders::_1));
        app->register_message_handler(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_IS_PLAYING_METHOD_ID,
                std::bind(&radio_service::on_message_is_playing, this,
                          std::placeholders::_1));
        app->register_message_handler(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_GET_VOLUME_METHOD_ID,
                std::bind(&radio_service::on_message_get_volume, this,
                          std::placeholders::_1));
        app->register_message_handler(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_CHANGE_VOLUME_METHOD_ID,
                std::bind(&radio_service::on_message_change_volume, this,
                          std::placeholders::_1));
        app->register_message_handler(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_SWITCH_STATION_METHOD_ID,
                std::bind(&radio_service::on_message_switch_station, this,
                          std::placeholders::_1));
        app->register_message_handler(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_SET_CAMERA_ACTIVE_METHOD_ID,
                std::bind(&radio_service::on_message_camera_active, this,
                          std::placeholders::_1));

        app->register_message_handler(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                RADIO_VIDEO_CONTROL_METHOD_ID,
                std::bind(&radio_service::on_video_control, this, std::placeholders::_1));
        app->register_message_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_SLIDE_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &request){on_slide(request);});
        app->register_message_handler(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID,CONTROLLER_MEASUREMENT_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &message){
                    auto p=message->get_payload();measurement::Reply r;
                    if(p&&measurement::decode(p->get_data(),p->get_length(),r))slide_server_.receive(std::move(r));
                });
        app->request_service(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID);
        slide_server_.start([this](const measurement::Request &q){
            auto request=vsomeip::runtime::get()->create_request();request->set_service(CONTROLLER_SERVICE_ID);
            request->set_instance(CONTROLLER_INSTANCE_ID);request->set_method(CONTROLLER_MEASUREMENT_METHOD_ID);
            auto data=vsomeip::runtime::get()->create_payload();data->set_data(measurement::encode(q));request->set_payload(data);app->send(request);
        });
        app->offer_event(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_VIDEO_FRAME_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{RADIO_VIDEO_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_EVENT, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_RELIABLE);

        std::set<vsomeip::eventgroup_t> its_groups_radio;
        its_groups_radio.insert(RADIO_EVENTGROUP_ID);
        app->offer_event(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_VOLUME_EVENT_ID,
                its_groups_radio,
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        app->offer_event(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_STATION_EVENT_ID,
                its_groups_radio,
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        app->offer_event(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_SONG_EVENT_ID,
                its_groups_radio,
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        app->offer_event(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_ARTIST_EVENT_ID,
                its_groups_radio,
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        app->offer_event(
                RADIO_SERVICE_ID,
                RADIO_INSTANCE_ID,
                RADIO_HEALTH_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{RADIO_HEALTH_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);

        app->register_availability_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                std::bind(&radio_service::on_engine_availability, this,
                          std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
        app->request_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
        std::set<vsomeip::eventgroup_t> its_groups;
        its_groups.insert(ENGINE_EVENTGROUP_ID);
        app->request_event(
                ENGINE_SERVICE_ID,
                ENGINE_INSTANCE_ID,
                ENGINE_REVERSE_EVENT_ID,
                its_groups,
                vsomeip::event_type_e::ET_FIELD);
        app->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_EVENTGROUP_ID);
        app->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                           ENGINE_MODE_EVENT_ID,
                           std::set<vsomeip::eventgroup_t>{ENGINE_MODE_EVENTGROUP_ID},
                           vsomeip::event_type_e::ET_FIELD);
        app->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MODE_EVENTGROUP_ID);
        app->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID,
            [this](const std::shared_ptr<vsomeip::message> &event) {
                const auto payload = event->get_payload();
                drive::Motion motion;
                if (!payload || !drive::decode_motion(payload->get_data(), payload->get_length(), motion)) return;
                std::lock_guard<std::mutex> lock(main_mutex);
                if (motion_sequence_ && !drive::newer(motion.sequence, motion_sequence_)) return;
                motion_sequence_ = motion.sequence;
                video_blocked_.store(demo_modes::video_blocked(motion.speed_mm_s));
            });
        app->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID,
                           std::set<vsomeip::eventgroup_t>{ENGINE_MOTION_EVENTGROUP_ID},
                           vsomeip::event_type_e::ET_FIELD);
        app->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
        app->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                                      ENGINE_MODE_EVENT_ID,
                std::bind(&radio_service::on_engine_mode_event, this,
                          std::placeholders::_1));

        app->register_message_handler(
                ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_REVERSE_EVENT_ID,
                std::bind(&radio_service::on_engine_reverse_event, this,
                        std::placeholders::_1));

        main_thread = std::thread(&radio_service::run,this);
        cpu_thread = std::thread(&radio_service::run_cpu,this);
        return true;
    }

    void start() {
        app->start();
    }

    void stop() {
        if (!main_running.exchange(false)) return;
        main_condition.notify_all(); cpu_condition_.notify_all();
        slide_server_.stop();
        app->release_service(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID);
        app->clear_all_handler();
        app->unsubscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
        app->release_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID);
        app->unsubscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MODE_EVENTGROUP_ID);
        app->release_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MODE_EVENT_ID);
        app->unsubscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_EVENTGROUP_ID);
        app->release_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_REVERSE_EVENT_ID);
        app->release_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
        if (main_thread.joinable()) main_thread.join();
        if (cpu_thread.joinable()) cpu_thread.join();
        stop_offer();
        app->stop();
    }

    void offer() {
        app->offer_service(RADIO_SERVICE_ID, RADIO_INSTANCE_ID);
        is_offered = true;
    }

    void stop_offer() {
        app->stop_offer_service(RADIO_SERVICE_ID, RADIO_INSTANCE_ID);
    }

    void on_tune(const std::shared_ptr<vsomeip::message> &request) {
        controller::Command command;
        auto payload = request->get_payload();
        if (!payload || !controller::decode(payload->get_data(), payload->get_length(), command))
            return;
        if (command.target != controller::Target::Multimedia) return;
        if (request->get_client() != CONTROLLER_SERVICE_ID) {
            vsomeip_identity::denied("MULTIMEDIA", request->get_client(), CONTROLLER_SERVICE_ID);
            command.status = controller::Status::Denied;
            auto reply = vsomeip::runtime::get()->create_response(request);
            auto bytes = vsomeip::runtime::get()->create_payload();
            bytes->set_data(controller::encode(command));
            reply->set_payload(bytes);
            app->send(reply);
            return;
        }
        if (command.status == controller::Status::Unknown) {
            command.value = tuning_.value(command.knob);
            command.status = command.value == 0xffffffffu
                    ? controller::Status::Unsupported : controller::Status::Ok;
        } else if (command.status == controller::Status::Pending) {
            command.status = controller::valid(command)
                ? tuning_.apply(command.knob, command.value, cpu_thread.native_handle(),
                    false, shared_mutex_.available())
                : controller::Status::Invalid;
            if (command.status == controller::Status::Ok)
                main_condition.notify_all();
        } else return;
        auto reply = vsomeip::runtime::get()->create_response(request);
        auto data = vsomeip::runtime::get()->create_payload();
        data->set_data(controller::encode(command));
        reply->set_payload(data);
        app->send(reply);
    }

    bool moving_video(demo_cpu::Time now) const {
        return (camera_active_ && now-camera_reported_at_ < std::chrono::seconds(3)) ||
               (!video_blocked_.load() && video_server_.active(now));
    }
    void publish_video(bool allow_frame) {
        // The client and producer independently gate video
        // using the last accepted speed. Never take main_mutex
        // here: the synthetic worker can itself own it during CPU work.
        auto bytes=video_server_.tick(demo_cpu::Clock::now(),allow_frame && !video_blocked_.load());
        if (bytes.empty() || !main_running || video_blocked_.load()) return;
        auto payload=vsomeip::runtime::get()->create_payload();
        payload->set_data(bytes);
        app->notify(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_VIDEO_FRAME_EVENT_ID,payload);
    }
    void run_cpu() {
        demo_cpu::Runqueue queue;
        const auto period=demo_modes::cpu_period(cpu_config_.period_ms);
        auto release=demo_cpu::Clock::now();
        bool video_permitted=false;
        while (main_running) {
            // Video and synthetic CPU work deliberately share one worker.
            // In the slack between CPU releases, service faster media clocks
            // without bypassing a blocked or timed-out synthetic cycle.
            if (demo_cpu::Clock::now()<release) {
                publish_video(video_permitted);
                std::unique_lock<std::mutex> sleep(cpu_sleep_mutex_);
                const auto wake=video_server_.pending() ?
                    std::min(release,demo_cpu::Clock::now()+std::chrono::milliseconds(8)) : release;
                cpu_condition_.wait_until(sleep,wake,[&]{return !main_running.load();});
                continue;
            }
            if (!main_running) break;
            std::unique_lock<std::mutex> lock(main_mutex);
            const auto settings=tuning_.read();
            const bool video=moving_video(demo_cpu::Clock::now());
            if (!settings.cpu_ms || (!next_playing && !video)) {
                if (demo_garbage_.exchange(0)!=0) main_condition.notify_one();
                lock.unlock(); video_permitted=true;
                publish_video(true); release=demo_cpu::Clock::now()+period;
                continue;
            }
            if (!settings.mutex || settings.shared_mutex) lock.unlock();
            const auto budget=demo_modes::cpu_budget(settings.cpu_ms,video);
            const auto skipped_before = demo_cpu::skip_before(release,demo_cpu::Clock::now(),period);
            demo_mutex::Lock::Guard shared(shared_mutex_,settings.shared_mutex,[&]{
                return !main_running.load() || tuning_.read().shared_mutex!=settings.shared_mutex;
            });
            if(!shared) {
                const auto now=demo_cpu::Clock::now();
                const auto skipped_after=demo_cpu::advance_release(release,now,period);
                { std::lock_guard<std::mutex> metrics(cpu_metrics_mutex_);
                  cpu_window_.skipped(skipped_before+1+skipped_after,now); }
                video_permitted=false; publish_video(false);
                continue;
            }
            // Never wait for the cross-partition lock while holding main_mutex.
            if(settings.mutex && !lock.owns_lock()) lock.lock();
            std::uint64_t q0=0,q1=0;
            const bool have_q0=queue.read(q0);
            const auto start=demo_cpu::Clock::now();
            const auto cpu_start=demo_cpu::thread_cpu_ns();
            demo_cpu::work(budget);
            const auto consumed=demo_cpu::thread_cpu_ns()-cpu_start;
            const auto end=demo_cpu::Clock::now();
            if (lock.owns_lock()) lock.unlock();
            shared.release();
            const bool have_q=have_q0 && queue.read(q1) && q1>=q0;
            const double target=budget.count()/1000.0;
            const auto sample=demo_cpu::measure(release,start,end,consumed,target,
                cpu_config_.deadline_ms,have_q?(q1-q0)/1000000.0:-1.0);
            const auto skipped_after=demo_cpu::advance_release(release,end,period);
            {
                std::lock_guard<std::mutex> metrics(cpu_metrics_mutex_);
                cpu_window_.record(sample,end);
                cpu_window_.skipped(skipped_before+skipped_after,end);
            }
            const auto level=demo_garbage_level(target,end-start);
            if (demo_garbage_.exchange(level)!=level) main_condition.notify_one();
            video_permitted=true;
            publish_video(true);
        }
    }

    void run() {
        // Always publish the first effective volume as a SOME/IP field.
        uint32_t current_volume = std::numeric_limits<std::uint32_t>::max();
        bool currently_playing = false;
        uint32_t current_station = 0xffffffff;
        const radio_station_info_t *station_info = NULL;
        uint32_t current_song = 0;
        bool goto_next_song = true;
        std::chrono::time_point<std::chrono::system_clock> next_song_at;
        const auto initial_settings=tuning_.read();
        unsigned garbage_level = 0;
        bool garbage_level_changed = false;
        std::uint64_t demo_ram_bytes = std::uint64_t(tuning_.read().ram_mib)*1048576ULL;
        demo_ram_buffer ram_working_set;
        demo_ram_warning_state ram_warning;
        bool ram_warning_displayed = false;
        mm_demo::HealthTracker health_tracker(demo_ram_bytes);
        demo_health::Message cpu_health;
        auto next_health_report = std::chrono::steady_clock::now();
        std::uint32_t health_sequence = 0;

        std::unique_lock<std::mutex> its_lock(main_mutex);
        std::cout << "RADIO: Started main thread" << std::endl;

        if (!main_running) return;
        std::cout << "RADIO: fixed CPU period=" << cpu_config_.period_ms
                  << "ms cycle_deadline=" << cpu_config_.deadline_ms << "ms peak_budget="
                  << initial_settings.cpu_ms << "ms" << std::endl;

        if (demo_ram_bytes > 0) {
            std::cout << "RADIO: RAM demo enabled ("
                      << demo_ram_bytes / (1024ULL * 1024ULL)
                      << " MiB per song, 256 MiB safety headroom)" << std::endl;
        } else {
            std::cout << "RADIO: RAM demo disabled; set multimedia.ram_mib in the boot profile "
                      << "to enable per-song allocation" << std::endl;
        }

        offer();

        // The health field also serves as a one-second heartbeat. In normal
        // operation no journal parsing or metadata inference is required.
        const auto publish_health = [&](bool force) {
            const auto now = std::chrono::steady_clock::now();
            if (!force && now < next_health_report)
                return;
            health_tracker.refresh_ram(ram_working_set.allocated_bytes(),
                                       ram_warning.active(now));
            const bool heartbeat=now>=next_health_report;
            if (heartbeat) {
                std::lock_guard<std::mutex> metrics(cpu_metrics_mutex_);
                cpu_window_.take(cpu_health,now,tuning_.read().cpu_ms && (next_playing || moving_video(now)),
                                 demo_cpu::read_thread_cpu(cpu_thread.native_handle()));
                demo_cpu::log("RADIO",cpu_health);
                next_health_report=now+std::chrono::seconds(1);
            }
            auto health=cpu_health;
            const auto ram=health_tracker.snapshot(now);
            health.ram=ram.ram; health.ram_metrics_valid=ram.ram_metrics_valid;
            health.ram_requested_bytes=ram.ram_requested_bytes;
            health.ram_allocated_bytes=ram.ram_allocated_bytes;
            health.ram_allocation_failures=ram.ram_allocation_failures;
            // Change the sequence even if the measured values remain stable.
            health.shared_mutex=shared_mutex_.snapshot();
            health.sequence = ++health_sequence;
            auto payload = vsomeip::runtime::get()->create_payload();
            payload->set_data(demo_health::encode(health));
            app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_HEALTH_EVENT_ID, payload);
        };
        publish_health(true);

        while (main_running) {
            const auto settings = tuning_.read();
            const auto observed_garbage=demo_garbage_.load();
            if (observed_garbage!=garbage_level) {
                garbage_level=observed_garbage; garbage_level_changed=true;
            }
            const std::uint64_t new_ram_bytes =
                    std::uint64_t(settings.ram_mib) * 1024ULL * 1024ULL;
            if (new_ram_bytes != demo_ram_bytes) {
                demo_ram_bytes = new_ram_bytes;
                health_tracker.set_ram_requested(new_ram_bytes);
                if (!new_ram_bytes) {
                    ram_working_set.release();
                    health_tracker.record_ram_allocation(true, 0, false);
                } else if (next_playing) {
                    goto_next_song = true;
                }
                publish_health(true);
            }
            bool display = false;
            bool station_changed = false;
            // An orphaned Reverse heartbeat must not hold the lowered volume
            // forever if an engine connection becomes silent.
            if (engine_mode_seen_ &&
                std::chrono::steady_clock::now() - engine_mode_received_at_ >
                    std::chrono::seconds(4)) {
                engine_mode_seen_ = false;
                volume_policy_.set_mode(demo_modes::EngineMode::Slow);
            }

            const uint32_t wanted_volume = volume_policy_.current();
            if (wanted_volume != current_volume) {
                current_volume = wanted_volume;
                display = true;
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                            RADIO_VOLUME_EVENT_ID, payload_with_arg(current_volume));
            }

            if (next_radio_station != current_station) {
                current_station = next_radio_station;
                goto_next_song = true;
                station_info = get_radio_stations(current_station);
                display = true;
                station_changed = true;
            }

            if (next_playing) {
                if (!currently_playing) {
                    std::cout << "RADIO: Started playing" << std::endl;
                    goto_next_song = true;
                }
                currently_playing = true;

                if (goto_next_song) {
                    auto old = current_song;
                    do {
                        current_song = rand() % station_info->n_songs;
                    } while (old == current_song);
                    goto_next_song = false;
                    display = true;

                    if (demo_ram_bytes > 0) {
                        std::string failure_reason;
                        std::uint64_t partially_allocated_bytes = 0;
                        const auto allocation_started = std::chrono::steady_clock::now();

                        // Memory allocation can take seconds for large buffers.
                        // Do not hold the radio state mutex while touching pages.
                        its_lock.unlock();
                        const bool acquired = ram_working_set.acquire(
                                demo_ram_bytes, failure_reason, partially_allocated_bytes);
                        const auto allocation_elapsed = std::chrono::steady_clock::now()
                                - allocation_started;
                        its_lock.lock();

                        std::ostringstream ram_log;
                        ram_log << std::fixed << std::setprecision(1)
                                << "RADIO: RAM demo: requested="
                                << demo_ram_bytes / (1024.0 * 1024.0)
                                << "MiB result=" << (acquired ? "OK" : "FAILED")
                                << " duration="
                                << std::chrono::duration<double, std::milli>(
                                           allocation_elapsed).count()
                                << "ms";
                        if (!acquired)
                            ram_log << " allocated_before_rollback="
                                    << partially_allocated_bytes / (1024.0 * 1024.0)
                                    << "MiB reason=" << failure_reason;
                        std::cout << ram_log.str() << std::endl;

                        if (!acquired) {
                            // Every failure restarts the minimum display hold,
                            // even if the competing process has already exited.
                            ram_warning.record_failure(std::chrono::steady_clock::now());
                            std::cout << "RADIO: RAM demo: warning held for at least 15s "
                                         "after the latest allocation failure"
                                      << std::endl;
                        }
                        health_tracker.record_ram_allocation(
                                acquired, ram_working_set.allocated_bytes(),
                                ram_warning.active(std::chrono::steady_clock::now()));
                        // Publish the allocation result immediately, before a
                        // potentially long CPU workload can delay the warning.
                        publish_health(true);

                        // An intervening station or playback request makes the
                        // just-prepared song obsolete. Preserve any RAM warning
                        // that was already triggered while retrying the request.
                        if (!next_playing || next_radio_station != current_station) {
                            ram_working_set.release();
                            publish_health(true);
                            goto_next_song = true;
                            continue;
                        }
                        if (acquired)
                            ram_warning.clear_allocation_failure();
                    }

                    next_song_at = std::chrono::system_clock::now()
                            + 3s + (rand() % 3000) * 1ms;
                }
            } else {
                if (currently_playing)
                    std::cout << "RADIO: Paused playing" << std::endl;
                if (currently_playing)
                    ram_working_set.release();
                // Pausing stops allocation attempts, but does not cancel the
                // minimum warning duration after a prior allocation failure.
                ram_warning.clear_allocation_failure();
                currently_playing = false;
            }

            // The warning is a display state, not the result of the most recent
            // allocation alone. Do not republish station, title, or artist data
            // while it is active, including on song/station changes or when
            // CPU-induced garbage levels change.
            const bool show_ram_warning = ram_warning.active(std::chrono::steady_clock::now());
            if (show_ram_warning && !ram_warning_displayed) {
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_STATION_EVENT_ID,
                        payload_with_string(RADIO_RAM_FAILURE_MARKER));
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_SONG_EVENT_ID, payload_with_string("RAM"));
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_ARTIST_EVENT_ID, payload_with_string(""));
                ram_warning_displayed = true;
                std::cout << "RADIO: RAM demo: warning displayed" << std::endl;
            } else if (!show_ram_warning && ram_warning_displayed) {
                ram_warning_displayed = false;
                display = true;
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_STATION_EVENT_ID, payload_with_string(station_info->name));
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - ram_warning.last_failure_at());
                std::cout << "RADIO: RAM demo: warning cleared after "
                          << elapsed.count()
                          << "ms; resuming normal metadata" << std::endl;
            } else if (station_changed && !ram_warning_displayed) {
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_STATION_EVENT_ID, payload_with_string(station_info->name));
            }

            if (next_playing) {
                if ((display || garbage_level_changed) && !ram_warning_displayed) {
                    struct song_info_t *song = &station_info->songs[current_song];
                    const std::string title = demo_corrupt_text(song->name, garbage_level, current_song);
                    const std::string artist = demo_corrupt_text(song->artist, garbage_level,
                            current_song + current_station + 3);
                    app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_SONG_EVENT_ID,
                            payload_with_string(title));
                    app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_ARTIST_EVENT_ID,
                            payload_with_string(artist));
                    if (display) {
                        std::cout << "RADIO: Playing song \""
                                  << song->name << "\" by " << song->artist
                                  << " (on " << station_info->name << ") "
                                  << std::dec << current_volume << "% volume"
                                  << std::endl;
                    }
                    if (garbage_level_changed) {
                        // Confirm that the new corruption level was actually
                        // published, not merely detected by the CPU workload.
                        std::cout << "RADIO: Republished song metadata: garbage="
                                  << std::dec << garbage_level << "/12"
                                  << " title_bytes=" << title.size()
                                  << " artist_bytes=" << artist.size()
                                  << std::endl;
                    }
                    garbage_level_changed = false;
                }
            } else if (!ram_warning_displayed) {
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_SONG_EVENT_ID, payload_with_string("-off-"));
                app->notify(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                        RADIO_ARTIST_EVENT_ID, payload_with_string(""));
            }
            if (ram_warning_displayed)
                garbage_level_changed = false;

            // CPU releases are independent of songs, RAM warnings and health.
            {
                // While the RAM warning is visible, wake periodically so its
                // 15-second hold can end without waiting for another song.
                // This also works when playback is paused and CPU load is off.
                if (ram_warning_displayed) {
                    main_condition.wait_for(its_lock, 250ms);
                    if (next_playing && std::chrono::system_clock::now() >= next_song_at)
                        goto_next_song = true;
                } else if (!next_playing) {
                    // Continue the health heartbeat while playback is paused.
                    main_condition.wait_until(its_lock, next_health_report);
                } else {
                    // Wake for either a song transition or the health heartbeat.
                    // The two deadlines use different clocks, so compare their
                    // remaining durations rather than their time points.
                    const auto song_wait = std::chrono::duration_cast<
                            std::chrono::steady_clock::duration>(
                            next_song_at - std::chrono::system_clock::now());
                    const auto health_wait = next_health_report -
                            std::chrono::steady_clock::now();
                    const auto wait = std::min(song_wait, health_wait);
                    if (wait > std::chrono::steady_clock::duration::zero())
                        main_condition.wait_for(its_lock, wait);
                    if (next_playing && std::chrono::system_clock::now() >= next_song_at)
                        goto_next_song = true;
                }
                publish_health(false);
            }
        }
    }

    void on_message_set_playing(const std::shared_ptr<vsomeip::message> &_request) {
        bool arg = get_arg0(_request) != 0;
        bool was_playing;

        if (verbose)
            std::cout << "RADIO: Received set_playing "
                      << arg
                      << " from Client/Session ["
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_client() << "/"
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_session() << "] "
                      << std::endl;

        was_playing = set_playing (arg);

        std::shared_ptr<vsomeip::message> its_response = response (_request, was_playing ? 1 : 0);
        app->send(its_response);
    }

    void on_message_is_playing(const std::shared_ptr<vsomeip::message> &_request) {
        if (verbose)
            std::cout << "RADIO: Received is_playing "
                      << "from Client/Session ["
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_client() << "/"
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_session() << "] "
                      << std::endl;

        std::shared_ptr<vsomeip::message> its_response = response (_request, get_playing () ? 1 : 0);
        app->send(its_response);
    }

    void on_message_change_volume(const std::shared_ptr<vsomeip::message> &_request) {
        int32_t arg = (int32_t)get_arg0(_request);
        uint32_t result;

        if (verbose)
            std::cout << "RADIO: Received change_volume "
                      << arg
                      << " from Client/Session ["
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_client() << "/"
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_session() << "] "
                      << std::endl;

        result = change_volume (arg);

        std::shared_ptr<vsomeip::message> its_response = response (_request, result);
        app->send(its_response);
    }

    void on_message_get_volume(const std::shared_ptr<vsomeip::message> &_request) {
        if (verbose)
            std::cout << "RADIO: Received get_volume "
                      << "from Client/Session ["
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_client() << "/"
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_session() << "] "
                      << std::endl;

        uint32_t volume = get_volume();

        std::shared_ptr<vsomeip::message> its_response = response (_request, volume);
        app->send(its_response);
    }

    void on_message_switch_station(const std::shared_ptr<vsomeip::message> &_request) {
        if (verbose)
            std::cout << "RADIO: Received switch_station "
                      << "from Client/Session ["
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_client() << "/"
                      << std::setw(4) << std::setfill('0') << std::hex << _request->get_session() << "] "
                      << std::endl;

        switch_station();

        std::shared_ptr<vsomeip::message> its_response = response (_request, 0);
        app->send(its_response);
    }

    void on_slide(const std::shared_ptr<vsomeip::message> &request) {
        const auto p=request->get_payload();mm_slide::Request r;
        if(!p||!mm_slide::decode(p->get_data(),p->get_length(),r))return;
        auto send=[this,request](mm_slide::Bytes bytes){
            auto reply=vsomeip::runtime::get()->create_response(request);auto data=vsomeip::runtime::get()->create_payload();
            data->set_data(bytes);reply->set_payload(data);app->send(reply);
        };
        if(request->get_client()!=MULTIMEDIA_CLIENT_ID){send(mm_slide::encode(mm_slide::Failure{r.token,mm_slide::Error::Denied}));return;}
        const auto token=r.token;
        if(!slide_server_.submit(std::move(r),send))send(mm_slide::encode(mm_slide::Failure{token,mm_slide::Error::Busy}));
    }
    void on_video_control(const std::shared_ptr<vsomeip::message> &request) {
        if (request->get_client()!=MULTIMEDIA_CLIENT_ID) {
            vsomeip_identity::denied("VIDEO",request->get_client(),MULTIMEDIA_CLIENT_ID); return;
        }
        const auto payload=request->get_payload();
        mm_stream::Command command;
        if (!payload || !mm_stream::decode(payload->get_data(),payload->get_length(),command)) return;
        auto bytes=command.action==mm_stream::Action::List ?
            mm_stream::encode(video_server_.catalog(command)) :
            mm_stream::encode(video_server_.command(command,demo_cpu::Clock::now()));
        if (bytes.empty()) return;
        auto reply=vsomeip::runtime::get()->create_response(request);
        auto data=vsomeip::runtime::get()->create_payload(); data->set_data(bytes); reply->set_payload(data);
        app->send(reply);
    }

    void on_message_camera_active(const std::shared_ptr<vsomeip::message> &_request) {
        const auto payload = _request->get_payload();
        if (!payload || payload->get_length() != 4)
            return;
        const auto value = payload_get_arg(payload);
        if (value > 1)
            return;
        {
            std::lock_guard<std::mutex> lock(main_mutex);
            camera_active_ = value == 1;
            camera_reported_at_ = std::chrono::steady_clock::now();
            main_condition.notify_one();
        }
        app->send(response(_request, value));
    }

    void on_engine_mode_event(const std::shared_ptr<vsomeip::message> &_event) {
        const auto payload = _event->get_payload();
        if (!payload || payload->get_length() != 4)
            return;
        demo_modes::EngineMode mode;
        if (!demo_modes::decode_mode(payload_get_arg(payload), mode))
            return;
        std::lock_guard<std::mutex> lock(main_mutex);

        engine_mode_seen_ = true;
        engine_mode_received_at_ = std::chrono::steady_clock::now();
        volume_policy_.set_mode(mode);
        main_condition.notify_one();
    }

    void on_engine_reverse_event(const std::shared_ptr<vsomeip::message> &_event) {
        bool reversed = get_arg0(_event) != 0;
        if (verbose)
            std::cout << "RADIO: Received event: "
                      << (reversed ? "engine reversed" : "engine forward")
                      << std::endl;
        set_reversed(reversed);
    }

    void on_engine_availability(vsomeip::service_t _service, vsomeip::instance_t _instance, bool _is_available) {
        std::cout << "Engine Service is "
                << (_is_available ? "available." : "NOT available.")
                << std::endl;

        std::lock_guard<std::mutex> its_lock(main_mutex);
        engine_available = _is_available;
        if (!_is_available) {
            motion_sequence_ = 0; // keep last speed decision until new telemetry
            engine_mode_seen_ = false;
            volume_policy_.set_mode(demo_modes::EngineMode::Slow);
            main_condition.notify_one();
        }
    }

private:
    bool set_playing (bool new_playing) {
        std::unique_lock<std::mutex> its_lock(main_mutex);
        bool old = new_playing;

        if (next_playing != new_playing) {
            next_playing = new_playing;
            main_condition.notify_one();
        }

        return old;
    }

    bool get_playing (void) {
        std::unique_lock<std::mutex> its_lock(main_mutex);
        return next_playing;
    }

    uint32_t change_volume (int32_t delta_volume) {
        std::unique_lock<std::mutex> its_lock(main_mutex);
        const auto new_volume = volume_policy_.change(delta_volume);
        main_condition.notify_one();
        return new_volume;
    }

    uint32_t get_volume (void) {
        std::unique_lock<std::mutex> its_lock(main_mutex);
        return volume_policy_.current();
    }

    void switch_station (void) {
        std::unique_lock<std::mutex> its_lock(main_mutex);

        next_radio_station = (next_radio_station + 1) % n_radio_stations();
        main_condition.notify_one();
    }

    void set_reversed (bool new_reversed) {
        std::unique_lock<std::mutex> its_lock(main_mutex);
        // Legacy direction event is retained for older engine deployments.
        // Once the four-mode field arrives it is the single authority.
        if (!engine_mode_seen_) {
            volume_policy_.set_mode(new_reversed ? demo_modes::EngineMode::Reverse
                                                : demo_modes::EngineMode::Slow);
            main_condition.notify_one();
        }
    }

    std::shared_ptr< vsomeip::application > app;

    std::mutex main_mutex;
    std::condition_variable main_condition;
    std::atomic<bool> main_running;
    bool is_offered;
    bool engine_available;

    bool verbose;

    demo_modes::VolumePolicy volume_policy_;
    uint32_t next_radio_station;
    bool next_playing;
    bool engine_mode_seen_ = false;
    std::chrono::steady_clock::time_point engine_mode_received_at_{};
    bool camera_active_ = false;
    std::chrono::steady_clock::time_point camera_reported_at_{};

    const demo_cpu::Config cpu_config_;
    demo_tuning::Runtime tuning_;
    demo_mutex::Lock shared_mutex_;
    mm_slide::Server slide_server_{mm_slide::slide_directory()};
    mm_stream::Server video_server_{mm_video::media_directory()};
    std::uint32_t motion_sequence_ = 0;
    std::atomic<bool> video_blocked_{false};
    std::mutex cpu_sleep_mutex_,cpu_metrics_mutex_;
    std::condition_variable cpu_condition_;
    demo_cpu::Window cpu_window_;
    std::atomic<unsigned> demo_garbage_{0};
    std::thread main_thread,cpu_thread;
};

namespace {
volatile std::sig_atomic_t stopping=0;
void handle_signal(int) { stopping=1; }
}
int main() {
    radio_service radio;
    std::signal(SIGINT,handle_signal); std::signal(SIGTERM,handle_signal);
    if (!radio.init()) return 1;
    std::atomic<bool> returned{false};
    std::thread watcher([&]{
        while (!stopping && !returned.load()) std::this_thread::sleep_for(100ms);
        radio.stop();
    });
    radio.start(); returned=true; watcher.join();
    // Work around dlt-daemon timeout on exit.
    _exit(0);
}
