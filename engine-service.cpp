#include <atomic>
#include <cerrno>
#include <cstdint>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <condition_variable>
#include <functional>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <set>
#include <string>
#include <thread>
#include <chrono>

using namespace std::literals::chrono_literals;

#include <vsomeip/vsomeip.hpp>

#include "services.hpp"
#include "vsomeip-identity.hpp"
#include "demo-health.hpp"
#include "engine-memory.hpp"
#include "demo-modes.hpp"
#include "drive-protocol.hpp"
#include "vehicle-dynamics.hpp"
#include "demo-tuning.hpp"
#include "demo-profiles.hpp"
#include "demo-cpu.hpp"
#include "demo-shared-mutex.hpp"

class engine_service {
public:
    engine_service() :
            app(vsomeip::runtime::get()->create_application("Engine")),
            main_running(true),
            mode_(demo_modes::EngineMode::Parking),
            cpu_config_{demo_profiles::active().engine_period,demo_profiles::active().engine_deadline},
            tuning_({demo_profiles::active().get(controller::Target::Engine,controller::Knob::DemoCpu),
                     demo_profiles::active().get(controller::Target::Engine,controller::Knob::DemoRam),
                     demo_profiles::active().get(controller::Target::Engine,controller::Knob::DemoMutex),0,
                     demo_profiles::active().get(controller::Target::Engine,controller::Knob::SharedMutex)},cpu_config_.period_ms),
            cpu_window_(cpu_config_) {
    }

    bool init() {
        if(!shared_mutex_.available()) {
            std::cerr << "ENGINE: shared mutex mapping unavailable" << std::endl;
            if(tuning_.read().shared_mutex) return false;
        }
        std::lock_guard<std::mutex> its_lock(main_mutex);

        if (!vsomeip_identity::init(app, ENGINE_SERVICE_ID)) {
            std::cerr << "Couldn't initialize application" << std::endl;
            return false;
        }

        app->register_state_handler(
                std::bind(&engine_service::on_state, this,
                        std::placeholders::_1));

        app->register_message_handler(
                ENGINE_SERVICE_ID,
                ENGINE_INSTANCE_ID,
                ENGINE_GET_REVERSE_METHOD_ID,
                std::bind(&engine_service::on_get_reverse, this,
                          std::placeholders::_1));
        app->register_message_handler(
                ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                ENGINE_SET_MODE_METHOD_ID,
                std::bind(&engine_service::on_set_mode, this,
                          std::placeholders::_1));

        std::set<vsomeip::eventgroup_t> its_groups;
        app->register_message_handler(
                ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, DEMO_TUNE_METHOD_ID,
                std::bind(&engine_service::on_tune, this, std::placeholders::_1));

        its_groups.insert(ENGINE_EVENTGROUP_ID);
        app->offer_event(
                ENGINE_SERVICE_ID,
                ENGINE_INSTANCE_ID,
                ENGINE_REVERSE_EVENT_ID,
                its_groups,
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        app->offer_event(
                ENGINE_SERVICE_ID,
                ENGINE_INSTANCE_ID,
                ENGINE_MODE_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{ENGINE_MODE_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        app->offer_event(
                ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                ENGINE_PARKING_HOLD_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{ENGINE_MODE_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        app->offer_event(
                ENGINE_SERVICE_ID,
                ENGINE_INSTANCE_ID,
                ENGINE_HEALTH_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{ENGINE_HEALTH_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);

        app->offer_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{ENGINE_MOTION_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);

        main_thread = std::thread(&engine_service::run,this);
        cpu_thread = std::thread(&engine_service::run_cpu,this);
        const auto rt = demo_profiles::active().get(controller::Target::Engine,controller::Knob::RtPriority);
        if (rt && tuning_.apply(controller::Knob::RtPriority, rt, cpu_thread.native_handle(),
                                demo_profiles::active().engine_allow_rt != 0) != controller::Status::Ok) {
            std::cerr << "ENGINE: configured RT priority denied by scheduler" << std::endl;
        }
        ram_thread = std::thread(&engine_service::run_ram,this);
        return true;
    }

    void start() {
        app->start();
    }

    void stop() {
        if (!main_running.exchange(false)) return;
        main_condition.notify_all(); cpu_condition_.notify_all(); ram_condition_.notify_all();
        app->clear_all_handler();
        if (main_thread.joinable()) main_thread.join();
        if (cpu_thread.joinable()) cpu_thread.join();
        if (ram_thread.joinable()) ram_thread.join();
        stop_offer();
        app->stop();
    }

    void offer() {
        app->offer_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
    }

    void stop_offer() {
        app->stop_offer_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
    }

    void on_state(vsomeip::state_type_e _state) {
        std::cout << "Application " << app->get_name() << " is "
        << (_state == vsomeip::state_type_e::ST_REGISTERED ?
                "registered." : "deregistered.") << std::endl;

        const bool online = _state == vsomeip::state_type_e::ST_REGISTERED;
        is_registered.store(online);
        if (online) {
            // vSomeIP reconnects asynchronously. Replay current fields from
            // the control loop, without resetting the parking/CPU/RAM state.
            refresh_fields.store(true);
            main_condition.notify_all();
        }
    }

    // Call with lock held
    std::shared_ptr<vsomeip::payload> get_reverse_payload() {
        return payload_with_arg (vehicle_.reversing() ? 1 : 0);
    }

    void on_get_reverse(const std::shared_ptr<vsomeip::message> &_message) {
        std::cout << "ENGINE: Received get_reverse" << std::endl;
        std::shared_ptr<vsomeip::message> its_response = vsomeip::runtime::get()->create_response(_message);

        {
            std::lock_guard<std::mutex> its_lock(main_mutex);
            its_response->set_payload(get_reverse_payload());
        }

        app->send(its_response);
    }

    // Called with main_mutex held. Publishing each transition immediately
    // avoids waiting for the next 1 Hz health/mode heartbeat.
    void publish_mode_state(bool force) {
        if (!is_registered.load()) return;
        const bool reverse = vehicle_.reversing();
        if (force || !mode_announced_ || reverse != reverse_announced_) {
            app->notify(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                        ENGINE_REVERSE_EVENT_ID, get_reverse_payload(), force);
            reverse_announced_ = reverse;
        }
        if (force || !mode_announced_ || mode_ != announced_mode_) {
            app->notify(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                        ENGINE_MODE_EVENT_ID,
                        payload_with_arg(static_cast<std::uint32_t>(mode_)), force);
            announced_mode_ = mode_;
        }
        mode_announced_ = true;
    }

    void publish_parking_hold_state() {
        if (!is_registered.load()) return;
        app->notify(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                    ENGINE_PARKING_HOLD_EVENT_ID,
                    payload_with_arg(mode_ == demo_modes::EngineMode::Parking ? 1u : 0u), true);
    }

    void publish_motion() {
        if (!is_registered.load()) return;
        if (++motion_sequence_==0) ++motion_sequence_;
        auto payload=vsomeip::runtime::get()->create_payload();
        payload->set_data(drive::encode_motion(vehicle_.motion(motion_sequence_)));
        app->notify(ENGINE_SERVICE_ID,ENGINE_INSTANCE_ID,ENGINE_MOTION_EVENT_ID,payload,true);
    }

    // Synchronize legacy mode/parking/reverse fields with the physical model.
    // Called after integrating or accepting a command, under main_mutex.
    bool sync_vehicle() {
        const bool changed=mode_!=vehicle_.mode();
        if (changed) { mode_=vehicle_.mode(); ++mode_generation_; }
        publish_mode_state(false);
        if (changed) publish_parking_hold_state();
        return changed;
    }

    void on_set_mode(const std::shared_ptr<vsomeip::message> &request) {
        const auto payload=request->get_payload();
        drive::Command cmd;
        if (!payload || !drive::decode(payload->get_data(),payload->get_length(),cmd)) return;
        if (request->get_client()!=CONTROLLER_SERVICE_ID) {
            vsomeip_identity::denied("ENGINE",request->get_client(),CONTROLLER_SERVICE_ID);
            cmd.status=drive::Status::Denied;
        } else if (cmd.status!=drive::Status::Pending || (cmd.mode==drive::Mode::Reverse && !cmd.reverse_limit_mm_s)) cmd.status=drive::Status::Invalid;
        else {
            std::lock_guard<std::mutex> lock(main_mutex);
            const auto before=vehicle_.motion(1);
            cmd.status=vehicle_.apply(cmd.mode,cmd.flags,drive::Lease::Clock::now(),cmd.reverse_limit_mm_s);
            sync_vehicle();
            if (before.mode!=vehicle_.mode() || before.emergency!=vehicle_.emergency()) publish_motion();
            main_condition.notify_all();
        }
        auto reply=vsomeip::runtime::get()->create_response(request);
        auto data=vsomeip::runtime::get()->create_payload();
        data->set_data(drive::encode(cmd)); reply->set_payload(data); app->send(reply);
    }

    void on_tune(const std::shared_ptr<vsomeip::message> &request) {
        controller::Command command;
        auto payload = request->get_payload();
        if (!payload || !controller::decode(payload->get_data(), payload->get_length(), command))
            return;
        if (command.target != controller::Target::Engine) return;
        if (request->get_client() != CONTROLLER_SERVICE_ID) {
            vsomeip_identity::denied("ENGINE", request->get_client(), CONTROLLER_SERVICE_ID);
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
                    demo_profiles::active().engine_allow_rt != 0, shared_mutex_.available())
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

    void run_cpu() {
        demo_cpu::Runqueue queue;
        const auto period = demo_modes::cpu_period(cpu_config_.period_ms);
        auto release = demo_cpu::Clock::now();
        while (main_running) {
            {
                std::unique_lock<std::mutex> lock(cpu_sleep_mutex_);
                cpu_condition_.wait_until(lock,release,[&]{return !main_running.load();});
            }
            if (!main_running) break;
            std::unique_lock<std::mutex> state_lock(main_mutex);
            const auto settings = tuning_.read();
            const auto mode = mode_;
            if (!settings.cpu_ms) {
                state_lock.unlock();
                release = demo_cpu::Clock::now()+period;
                continue;
            }
            // The held mutex remains an explicit *synthetic* blocking demo.
            // Otherwise the control thread and callbacks run independently.
            if (!settings.mutex || settings.shared_mutex) state_lock.unlock();
            const auto budget = demo_modes::cpu_budget(settings.cpu_ms,mode==demo_modes::EngineMode::Fast);
            const auto skipped_before = demo_cpu::skip_before(release,demo_cpu::Clock::now(),period);
            demo_mutex::Lock::Guard shared(shared_mutex_,settings.shared_mutex,[&]{
                return !main_running.load() || tuning_.read().shared_mutex!=settings.shared_mutex;
            });
            if(!shared) {
                const auto now=demo_cpu::Clock::now();
                const auto skipped_after=demo_cpu::advance_release(release,now,period);
                std::lock_guard<std::mutex> metrics(cpu_metrics_mutex_);
                cpu_window_.skipped(skipped_before+1+skipped_after,now);
                continue;
            }
            // Never wait for the cross-partition lock while holding main_mutex.
            if(settings.mutex && !state_lock.owns_lock()) state_lock.lock();
            std::uint64_t q0=0,q1=0;
            const bool have_q0 = queue.read(q0);
            const auto started = demo_cpu::Clock::now();

            const auto cpu_start = demo_cpu::thread_cpu_ns();
            demo_cpu::work(budget);
            const auto cpu_ns = demo_cpu::thread_cpu_ns()-cpu_start;
            const auto ended = demo_cpu::Clock::now();
            if (state_lock.owns_lock()) state_lock.unlock();
            shared.release();
            const bool have_q = have_q0 && queue.read(q1) && q1>=q0;
            const auto sample = demo_cpu::measure(release,started,ended,cpu_ns,
                budget.count()/1000.0,cpu_config_.deadline_ms,have_q ? (q1-q0)/1000000.0 : -1.0);
            const auto skipped_after = demo_cpu::advance_release(release,ended,period);
            {
                std::lock_guard<std::mutex> lock(cpu_metrics_mutex_);
                cpu_window_.record(sample,ended);
                cpu_window_.skipped(skipped_before+skipped_after,ended);
            }
        }
    }

    void request_ram(std::uint64_t bytes) {
        std::lock_guard<std::mutex> lock(ram_mutex_);
        ram_request_=bytes; ++ram_generation_;
        ram_health_.ram_requested_bytes=bytes;
        ram_health_.ram_metrics_valid=false; // old allocation not evidence of the new one
        if (ram_health_.ram != demo_health::Level::Failed) ram_health_.ram=demo_health::Level::Unknown;
        ram_condition_.notify_one();
    }

    void run_ram() {
        engine_demo::demo_ram_buffer buffer;
        engine_demo::demo_ram_warning_state warning;
        std::uint64_t processed=0;
        std::unique_lock<std::mutex> lock(ram_mutex_);
        while (main_running) {
            ram_condition_.wait_for(lock,std::chrono::seconds(1),[&]{
                return !main_running || processed!=ram_generation_;
            });
            if (!main_running) break;
            if (processed==ram_generation_) {
                if (ram_health_.ram_metrics_valid && ram_health_.ram==demo_health::Level::Failed &&
                    !warning.active(demo_cpu::Clock::now())) ram_health_.ram=demo_health::Level::Normal;
                continue;
            }
            const auto generation=ram_generation_, bytes=ram_request_;
            lock.unlock();
            std::string reason; std::uint64_t rolled_back=0;
            const auto start=demo_cpu::Clock::now();
            const bool acquired=buffer.acquire(bytes,reason,rolled_back);
            const auto now=demo_cpu::Clock::now();
            if (!acquired) warning.record_failure(now);
            else if (!bytes) warning=engine_demo::demo_ram_warning_state{};
            else warning.clear_allocation_failure();
            std::ostringstream line;
            line << std::fixed << std::setprecision(1) << "ENGINE: RAM demo: requested=" << bytes/1048576.0
                 << "MiB result=" << (acquired?"OK":"FAILED") << " duration=" << demo_cpu::ms(now-start)
                 << "ms allocated=" << (acquired?bytes/1048576.0:0) << "MiB rolled_back=" << rolled_back/1048576.0 << "MiB";
            if (!acquired) line << " reason=" << reason;
            std::cout << line.str() << std::endl;
            lock.lock(); processed=generation;
            if (!acquired) demo_cpu::add(ram_health_.ram_allocation_failures);
            ram_health_.ram_allocated_bytes=acquired?bytes:0;
            if (generation==ram_generation_) {
                ram_health_.ram_metrics_valid=true;
                ram_health_.ram=warning.active(now)?demo_health::Level::Failed:demo_health::Level::Normal;
            }
            main_condition.notify_all();
        }
        lock.unlock(); buffer.release();
    }

    void run() {
        demo_health::Message health;
        auto next_health_report=demo_cpu::Clock::now();
        auto next_motion_report=next_health_report;
        auto previous_tick=next_health_report;
        std::uint64_t prepared_generation=0, prepared_bytes=UINT64_MAX;
        std::unique_lock<std::mutex> lock(main_mutex);
        if (!main_running) return;
        // No autonomous journey in Engine; start parked.
        offer();
        publish_mode_state(true); publish_parking_hold_state(); publish_motion();
        std::cout << "ENGINE: fixed CPU period=" << cpu_config_.period_ms
                  << "ms cycle_deadline=" << cpu_config_.deadline_ms << "ms peak_budget="
                  << tuning_.read().cpu_ms << "ms" << std::endl;
        while (main_running) {
            const auto now=demo_cpu::Clock::now();
            const bool was_emergency=vehicle_.emergency();
            if (now-previous_tick>std::chrono::milliseconds(100))
                std::cerr << "ENGINE: vehicle simulation late by " << demo_cpu::ms(now-previous_tick) << "ms (elapsed time)\n";
            previous_tick=now;
            vehicle_.advance(now);
            bool changed=sync_vehicle();
            if (!was_emergency && vehicle_.emergency()) {
                std::cerr << "ENGINE: drive lease expired; emergency braking\n";
                changed=true;
            }
            const bool refresh=refresh_fields.exchange(false);
            if (refresh) { publish_mode_state(true); publish_parking_hold_state(); }
            if (refresh || changed || now>=next_motion_report) {
                publish_motion(); next_motion_report=now+std::chrono::milliseconds(200);
            }
            const auto settings=tuning_.read();
            const auto bytes=std::uint64_t(settings.ram_mib)*1048576ULL;
            if (prepared_generation!=mode_generation_ || prepared_bytes!=bytes) {
                prepared_generation=mode_generation_; prepared_bytes=bytes;
                std::cout << "ENGINE: " << demo_modes::name(mode_) << (mode_ == demo_modes::EngineMode::Parking?" (holding)":"") << "..." << std::endl;
                request_ram(bytes); changed=true;
            }
            const bool heartbeat=now>=next_health_report;
            if (heartbeat) {
                {
                    std::lock_guard<std::mutex> metrics_lock(cpu_metrics_mutex_);
                    cpu_window_.take(health,demo_cpu::Clock::now(),settings.cpu_ms!=0,
                                     demo_cpu::read_thread_cpu(cpu_thread.native_handle()));
                }
                health.phase_late_ms=demo_health::kUnknown; // journey timing now belongs to the UI
                demo_cpu::log("ENGINE",health);
                std::cout << "ENGINE: motion " << demo_modes::name(mode_) << " "
                          << vehicle_.motion(1).kmh() << " km/h, position=" << vehicle_.position() << " m"
                          << (vehicle_.emergency()?" emergency":"") << std::endl;
                next_health_report=now+std::chrono::seconds(1);
            }
            if (heartbeat || changed) {
                {
                    std::lock_guard<std::mutex> ram_lock(ram_mutex_);
                    health.ram=ram_health_.ram; health.ram_metrics_valid=ram_health_.ram_metrics_valid;
                    health.ram_requested_bytes=ram_health_.ram_requested_bytes;
                    health.ram_allocated_bytes=ram_health_.ram_allocated_bytes;
                    health.ram_allocation_failures=ram_health_.ram_allocation_failures;
                }
                health.shared_mutex=shared_mutex_.snapshot();
                ++health.sequence;
                auto payload=vsomeip::runtime::get()->create_payload();
                payload->set_data(demo_health::encode(health));
                if (is_registered.load()) app->notify(ENGINE_SERVICE_ID,ENGINE_INSTANCE_ID,ENGINE_HEALTH_EVENT_ID,payload);
                if (heartbeat && is_registered.load()) {
                    app->notify(ENGINE_SERVICE_ID,ENGINE_INSTANCE_ID,ENGINE_MODE_EVENT_ID,
                        payload_with_arg(static_cast<std::uint32_t>(mode_)),true);
                    publish_parking_hold_state();
                }
            }
            // No CPU work or RAM allocation in the control loop. The demo
            // mutex can still deliberately block it. Wake on mode/tuning.
            main_condition.wait_until(lock, now+std::chrono::milliseconds(20));
        }
    }

private:
    std::shared_ptr<vsomeip::application> app;
    std::atomic<bool> is_registered{false};
    std::atomic<bool> refresh_fields{false};

    std::mutex main_mutex;
    std::condition_variable main_condition;
    std::atomic<bool> main_running;

    // Engine state:
    demo_modes::EngineMode mode_;
    drive::Vehicle vehicle_{drive::Lease::Clock::now()};
    std::uint32_t motion_sequence_=0;
    std::uint64_t mode_generation_=1;
    bool mode_announced_ = false;
    bool reverse_announced_ = false;
    demo_modes::EngineMode announced_mode_ = demo_modes::EngineMode::Parking;

    const demo_cpu::Config cpu_config_;
    demo_tuning::Runtime tuning_;
    demo_mutex::Lock shared_mutex_;
    std::mutex cpu_sleep_mutex_,cpu_metrics_mutex_,ram_mutex_;
    std::condition_variable cpu_condition_,ram_condition_;
    demo_cpu::Window cpu_window_;
    demo_health::Message ram_health_;
    std::uint64_t ram_request_=0,ram_generation_=0;
    std::thread main_thread,cpu_thread,ram_thread;
};

namespace {
volatile std::sig_atomic_t stopping = 0;
void handle_signal(int) { stopping=1; }
}
int main() {
    engine_service engine;
    std::signal(SIGINT,handle_signal); std::signal(SIGTERM,handle_signal);
    if (!engine.init()) return 1;
    std::atomic<bool> returned{false};
    std::thread watcher([&]{
        while (!stopping && !returned.load()) std::this_thread::sleep_for(100ms);
        engine.stop();
    });
    engine.start(); returned=true; watcher.join();
    // Work around dlt-daemon timeout on exit.
    _exit(0);
}
