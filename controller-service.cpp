// AutoSD root-partition controller: read-only service-health monitoring,
// bounded opt-in tuning, and conservative QM-only demo load mitigation.
// NEVER accepts a filesystem path, service name or arbitrary systemctl args.
// IMPORTANT: SOME/IP app IDs are not an authentication mechanism. Tuning must
// only be enabled on an isolated, trusted demo network; this is not a safety
// controller or a substitute for certified FFI mechanisms.
#include "services.hpp"
#include "vsomeip-identity.hpp"
#include "demo-health.hpp"
#include "controller-measurements.hpp"
#include "drive-protocol.hpp"
#include "drive-state-machine.hpp"
#include "controller-auto-policy.hpp"
#include "controller-health-diagnostics.hpp"
#include "demo-tuning.hpp"
#include "demo-profiles.hpp"
#include "controller-host-ipc.hpp"
#include <vsomeip/vsomeip.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

namespace {
using Clock = std::chrono::steady_clock;
std::atomic<bool> signal_stop{false};
void on_signal(int) { signal_stop.store(true); }
constexpr std::array<vsomeip::service_t, 4> ids{{0, ENGINE_SERVICE_ID,
                                                  RADIO_SERVICE_ID, SENSORS_SERVICE_ID}};
constexpr std::array<vsomeip::event_t, 4> health_events{{0, ENGINE_HEALTH_EVENT_ID,
                                                         RADIO_HEALTH_EVENT_ID,
                                                         SENSORS_HEALTH_EVENT_ID}};
constexpr std::array<vsomeip::eventgroup_t, 4> health_groups{{0, ENGINE_HEALTH_EVENTGROUP_ID,
                                                               RADIO_HEALTH_EVENTGROUP_ID,
                                                               SENSORS_HEALTH_EVENTGROUP_ID}};
class Controller {
public:
    Controller()
      : app_(vsomeip::runtime::get()->create_application("Controller")),
        enabled_(demo_profiles::active().tuning_enabled != 0) {
        state_.tuning_enabled = enabled_ ? 1u : 0u;
        state_.auto_enabled = enabled_ && demo_profiles::active().auto_load_enabled ? 1u : 0u;
        std::cerr << "CONTROLLER AUTO: startup " << (state_.auto_enabled ? "ON" : "OFF") << '\n';
        state_.last.status = controller::Status::Unknown;
        auto_policy_.configured_baseline(demo_profiles::active().get(controller::Target::Multimedia,controller::Knob::DemoCpu));
    }
    bool init() {
        if (!app_ || !vsomeip_identity::init(app_, CONTROLLER_SERVICE_ID)) return false;
        app_->register_state_handler([this](vsomeip::state_type_e s) {
            const bool online = s == vsomeip::state_type_e::ST_REGISTERED;
            if (online)
                app_->offer_service(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID);
            std::lock_guard<std::mutex> lock(mutex_);
            registered_ = online;
            std::cerr << "CONTROLLER: SOME/IP "
                      << (online ? "registered" : "deregistered") << '\n';
            if (!online) {
                measurements_.invalidate(measurement::Reason::Source,Clock::now());
                // No deferred tuning writes across a lost routing session.
                queued_.clear();
                guardian_.disconnect(); drive_pending_=false; drive_sent_=false;
                agent_online_ = false;
                const auto now = Clock::now();
                if (pending_auto_serial_) auto_policy_.result(false, 0, now, true);
                if (manual_cpu_serial_) auto_policy_.manual_result(false, 0, now);
                pending_auto_serial_ = manual_cpu_serial_ = 0;
                auto_policy_.no_fresh_health();
                if (state_.last.status == controller::Status::Pending)
                    state_.last.status = controller::Status::Unavailable;
                for (unsigned i=1; i<4; ++i) {
                    auto &node = state_.nodes[i];
                    node.available = 0;
                    node.health = 4;
                    node.age_ms = 0xffffffffu;
                    node.cpu = controller::CpuDiagnostics{}; node.shared_mutex={};
                    last_health_[i] = Clock::time_point{};
                    windows_[i].clear(); window_seen_[i] = false;
                    for (unsigned k=(i == 2 ? 0u : 3u); k<controller::knob_count(i); ++k) {
                        node.statuses[k] = controller::Status::Unavailable;
                        node.values[k] = 0xffffffffu;
                        pending_serial_[i][k] = 0;
                    }
                    if (i == 2) node.parent_mask = 0xffffffffu;
                }
            }
            cv_.notify_all();
        });
        app_->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                CONTROLLER_MEASUREMENT_METHOD_ID, [this](const std::shared_ptr<vsomeip::message> &msg) {handle_measurement(msg);});
        app_->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                CONTROLLER_SET_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &request) {
                    handle_client_request(request);
                });
        app_->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                CONTROLLER_PROFILE_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &request) { handle_profile(request); });
        app_->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                CONTROLLER_DRIVE_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &request) { handle_drive(request); });
        app_->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                ENGINE_SET_MODE_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &reply) { receive_drive(reply); });
        app_->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID,
                [this](const std::shared_ptr<vsomeip::message> &msg) { receive_motion(msg); });
        app_->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{ENGINE_MOTION_EVENTGROUP_ID},vsomeip::event_type_e::ET_FIELD);
        app_->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
        app_->register_message_handler(SENSORS_SERVICE_ID,SENSORS_INSTANCE_ID,SENSORS_REAR_RANGE_EVENT_ID,
                [this](const std::shared_ptr<vsomeip::message> &msg) {
                    const auto p=msg->get_payload(); parking::Range r;
                    if (!p || !parking::decode(p->get_data(),p->get_length(),r)) return;
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (registered_ && state_.nodes[3].available) guardian_.observe_range(r,Clock::now());
                });
        app_->request_event(SENSORS_SERVICE_ID,SENSORS_INSTANCE_ID,SENSORS_REAR_RANGE_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{SENSORS_REAR_RANGE_EVENTGROUP_ID},vsomeip::event_type_e::ET_FIELD,
                vsomeip::reliability_type_e::RT_RELIABLE);
        app_->subscribe(SENSORS_SERVICE_ID,SENSORS_INSTANCE_ID,SENSORS_REAR_RANGE_EVENTGROUP_ID);
        app_->offer_event(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID,CONTROLLER_PARKING_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{CONTROLLER_PARKING_EVENTGROUP_ID},vsomeip::event_type_e::ET_FIELD,
                std::chrono::milliseconds::zero(),false,true,nullptr,vsomeip::reliability_type_e::RT_UNKNOWN);
        app_->offer_event(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                CONTROLLER_STATUS_EVENT_ID,
                std::set<vsomeip::eventgroup_t>{CONTROLLER_EVENTGROUP_ID},
                vsomeip::event_type_e::ET_FIELD, std::chrono::milliseconds::zero(),
                false, true, nullptr, vsomeip::reliability_type_e::RT_UNKNOWN);
        for (unsigned i=1; i<4; ++i) {
            app_->register_availability_handler(ids[i], 1,
                    [this,i](vsomeip::service_t, vsomeip::instance_t, bool available) {
                        std::lock_guard<std::mutex> lock(mutex_);
                        state_.nodes[i].available = available ? 1u : 0u;
                        if(!available && measurements_.observing(i)) measurements_.invalidate(measurement::Reason::Source,Clock::now());
                        if (i==1 && !available) { guardian_.disconnect(); drive_pending_=false; drive_sent_=false; }
                        if (i==3 && !available) guardian_.sensor_lost();
                        if (!available) {
                    state_.nodes[i].health = 4;
                    state_.nodes[i].cpu = controller::CpuDiagnostics{}; state_.nodes[i].shared_mutex={};
                    windows_[i].clear(); window_seen_[i]=false;
                    for (unsigned k=3; k<controller::knob_count(i); ++k) {
                        state_.nodes[i].statuses[k] = controller::Status::Unavailable;
                        state_.nodes[i].values[k] = 0xffffffffu;
                        pending_serial_[i][k] = 0;
                    }
                }
                        cv_.notify_all();
                    });
            app_->register_message_handler(ids[i], 1, health_events[i],
                    [this,i](const std::shared_ptr<vsomeip::message> &msg) {
                        receive_health(i, msg);
                    });
            app_->request_event(ids[i], 1, health_events[i],
                    std::set<vsomeip::eventgroup_t>{health_groups[i]},
                    vsomeip::event_type_e::ET_FIELD);
            app_->subscribe(ids[i], 1, health_groups[i]);
            app_->register_message_handler(ids[i], 1, DEMO_TUNE_METHOD_ID,
                    [this](const std::shared_ptr<vsomeip::message> &msg) {
                        receive_reply(msg);
                    });
            app_->request_service(ids[i], 1);
        }
        app_->register_availability_handler(CONTROLLER_AGENT_SERVICE_ID, 1,
                [this](vsomeip::service_t, vsomeip::instance_t, bool value) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (agent_online_ != value)
                        std::cerr << "CONTROLLER: QM agent SOME/IP service "
                                  << (value ? "AVAILABLE" : "UNAVAILABLE") << '\n';
                    agent_online_ = value;
                    if (!value) {
                        state_.nodes[2].parent_mask=0xffffffffu;
                        for (unsigned k=0; k<3; ++k) {
                            state_.nodes[2].statuses[k] = controller::Status::Unavailable;
                            state_.nodes[2].values[k] = 0xffffffffu;
                            pending_serial_[2][k] = 0;
                        }
                    }
                    cv_.notify_all();
                });
        app_->register_message_handler(CONTROLLER_AGENT_SERVICE_ID, 1,
                CONTROLLER_AGENT_APPLY_METHOD_ID,
                [this](const std::shared_ptr<vsomeip::message> &msg) {
                    receive_reply(msg);
                });
        app_->request_service(CONTROLLER_AGENT_SERVICE_ID, 1);
        return true;
    }
    void start() {
        // Keep the 1Hz status heartbeat independent of blocking systemctl
        // calls. A slow systemd manager must not make the UI appear stale.
        std::thread worker([this] { loop(); });
        std::thread driving([this] { drive_loop(); });
        std::thread observer([this] { observe_systemd(); });
        std::thread demo_observer([this] { observe_demo_values(); });
        std::thread dispatcher([this] { dispatch_commands(); });
        app_->start();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            running_ = false;
        }
        cv_.notify_all();
        worker.join(); driving.join();
        observer.join();
        demo_observer.join(); dispatcher.join();
    }
    void stop() { app_->stop(); }
private:
    void reply_drive(const std::shared_ptr<vsomeip::message> &request, const drive::Command &cmd) {
        auto reply=vsomeip::runtime::get()->create_response(request);
        auto payload=vsomeip::runtime::get()->create_payload();
        payload->set_data(drive::encode(cmd)); reply->set_payload(payload); app_->send(reply);
    }
    void handle_drive(const std::shared_ptr<vsomeip::message> &request) {
        const auto payload=request->get_payload();
        drive::Command cmd;
        if (!payload || !drive::decode(payload->get_data(),payload->get_length(),cmd)) return;
        if (request->get_client()!=MULTIMEDIA_CLIENT_ID) {
            vsomeip_identity::denied("CONTROLLER drive",request->get_client(),MULTIMEDIA_CLIENT_ID);
            cmd.status=drive::Status::Denied;
        } else if (cmd.status!=drive::Status::Pending) cmd.status=drive::Status::Invalid;
        else {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!registered_) cmd.status=drive::Status::Unavailable;
            else if (!state_.nodes[1].available && cmd.mode!=drive::Mode::Parking) cmd.status=drive::Status::Unavailable;
            else cmd.status=guardian_.request(cmd,Clock::now());
        }
        // ACK means admission of intent, NOT execution. The Engine's motion
        // FIELD is authoritative; a mediated transition may take seconds.
        reply_drive(request,cmd);
    }
    void receive_motion(const std::shared_ptr<vsomeip::message> &msg) {
        const auto payload=msg->get_payload(); drive::Motion motion;
        if (!payload || !drive::decode_motion(payload->get_data(),payload->get_length(),motion)) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (registered_ && state_.nodes[1].available && guardian_.observe(motion,Clock::now())) {
            if(measurements_.active() && (motion.mode!=measurement_mode_ || motion.emergency))
                measurements_.invalidate(measurement::Reason::Source,Clock::now());
        }
    }
    void receive_drive(const std::shared_ptr<vsomeip::message> &msg) {
        const auto payload=msg->get_payload(); drive::Command cmd;
        if (!payload || !drive::decode(payload->get_data(),payload->get_length(),cmd) ||
            cmd.status==drive::Status::Pending) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (!drive_pending_ || cmd.serial!=engine_command_.serial || cmd.mode!=engine_command_.mode ||
            cmd.flags!=engine_command_.flags || cmd.reverse_limit_mm_s!=engine_command_.reverse_limit_mm_s) return;
        drive_pending_=false;
        if (cmd.status!=drive::Status::Ok) {
            guardian_.trip(); drive_sent_=false;
            std::cerr << "CONTROLLER DRIVE: Engine rejected command: " << controller::status_name(cmd.status) << '\n';
        }
    }
    void drive_loop() {
        std::unique_lock<std::mutex> lock(mutex_);
        auto next_report=Clock::time_point{};
        auto previous=parking::State::Inactive;
        while (running_) {
            const auto now=Clock::now();
            if (registered_ && state_.nodes[1].available) {
                if (drive_pending_ && now-drive_sent_at_>=std::chrono::seconds(1)) {
                    guardian_.trip(); drive_pending_=drive_sent_=false;
                    std::cerr << "CONTROLLER DRIVE: Engine ACK timeout\n";
                }
                const bool was_fault=guardian_.fault();
                const auto action=guardian_.tick(now);
                if (!was_fault && guardian_.fault())
                    std::cerr << "CONTROLLER DRIVE: supervision timeout; emergency braking\n";
                const bool mode_changed=!drive_sent_ || action.mode!=engine_command_.mode ||
                    action.emergency!=(engine_command_.flags==drive::kEmergency);
                const bool changed=mode_changed || action.reverse_limit_mm_s!=engine_command_.reverse_limit_mm_s;
                const bool urgent=action.emergency || (mode_changed && (action.mode==drive::Mode::Halt || action.mode==drive::Mode::Parking));
                // A braking action supersedes a pending motion request. A
                // regular renewal never supersedes an unacknowledged one.
                if (changed && (!drive_pending_ || urgent))
                    std::cerr << "CONTROLLER DRIVE: authorize " << demo_modes::name(action.mode)
                              << (action.emergency?" (emergency)":"") << " cap=" << action.reverse_limit_mm_s << " mm/s"
                              << "; feedback=" << (guardian_.fresh(now)?std::to_string(guardian_.motion().kmh())+" km/h":"STALE") << '\n';
                if ((changed && (!drive_pending_ || urgent)) || (!drive_pending_ && action.mode!=drive::Mode::Parking &&
                                now-drive_sent_at_>=(action.mode==drive::Mode::Reverse?drive::kReverseRenewal:std::chrono::milliseconds(500)))) {
                    if (++engine_serial_==0) ++engine_serial_;
                    const auto flags=action.emergency?drive::kEmergency:
                        !mode_changed && action.mode!=drive::Mode::Parking?drive::kRenew:0u;
                    engine_command_={engine_serial_,action.mode,drive::Status::Pending,flags,action.reverse_limit_mm_s};
                    drive_pending_=drive_sent_=true; drive_sent_at_=now;
                    auto request=vsomeip::runtime::get()->create_request();
                    request->set_service(ENGINE_SERVICE_ID); request->set_instance(ENGINE_INSTANCE_ID);
                    request->set_method(ENGINE_SET_MODE_METHOD_ID);
                    auto data=vsomeip::runtime::get()->create_payload(); data->set_data(drive::encode(engine_command_));
                    request->set_payload(data);
                    lock.unlock(); app_->send(request); lock.lock();
                }
            } else guardian_.disconnect();
            const auto pa=state_.nodes[1].available?guardian_.parking_state():parking::State::Fault;
            if (registered_ && (pa!=previous || now>=next_report)) {
                if (++parking_sequence_==0) ++parking_sequence_;
                if(pa!=previous) std::cerr << "CONTROLLER PARKING: " << parking::label(pa) << '\n';
                previous=pa; next_report=now+std::chrono::milliseconds(200);
                auto data=vsomeip::runtime::get()->create_payload();
                data->set_data(parking::encode(parking::Report{parking_sequence_,pa}));
                lock.unlock(); app_->notify(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID,CONTROLLER_PARKING_EVENT_ID,data); lock.lock();
            }
            cv_.wait_for(lock,std::chrono::milliseconds(50),[&]{return !running_;});
        }
    }
    struct WindowCount { Clock::time_point at; std::uint32_t duration, misses; };
    void update_diagnostics(unsigned i,const demo_health::Message &data,Clock::time_point now) {
        auto &d=state_.nodes[i].cpu;
        controller::update_basic_cpu_diagnostics(d,data);
        if (!data.window_valid) { windows_[i].clear(); window_seen_[i]=false; return; }
        if (window_seen_[i] && data.window_sequence==window_sequences_[i]) return;
        auto &history=windows_[i];
        if (window_seen_[i] && (data.window_sequence<window_sequences_[i] ||
            now-window_times_[i]>std::chrono::milliseconds(2500))) history.clear();
        window_seen_[i]=true; window_sequences_[i]=data.window_sequence; window_times_[i]=now;
        d.window_valid=1; d.active=data.cpu_active; d.window_ms=data.window_ms;
        d.period_ms=data.cpu_period_ms; d.deadline_ms=data.cycle_deadline_ms; d.samples=data.cpu_samples;
        d.share=data.cpu_metrics_valid?data.cpu_share_centi_percent:0xffffffffu;
        d.off_ms=data.cpu_samples?data.cpu_off_ms:0xffffffffu;
        d.max_off_ms=data.cpu_samples?data.max_work_off_ms:0xffffffffu;
        d.runqueue_ms=data.runqueue_ms; d.max_runqueue_ms=data.max_runqueue_ms;
        d.max_release_late_ms=data.max_release_late_ms;
        d.work_misses=data.work_misses; d.work_total=data.cpu_deadline_misses; d.max_work_overrun_ms=data.cpu_overrun_ms;
        d.cycle_misses=data.cycle_misses; d.cycle_total=data.cycle_misses_total;
        d.max_cycle_overrun_ms=data.max_cycle_overrun_ms; d.skipped=data.skipped_releases; d.skipped_total=data.skipped_total;
        d.phase_late_ms=data.phase_late_ms; d.steal=data.guest_steal_centi_percent;
        if (data.window_ms && data.window_ms<=2500) history.push_back({now,data.window_ms,data.work_misses});
        while (!history.empty() && now-history.front().at>=std::chrono::seconds(60)) history.pop_front();
        std::uint64_t duration=0,misses=0;
        for (const auto &w:history) { duration+=w.duration; misses+=w.misses; }
        d.coverage_ms=static_cast<std::uint32_t>(duration);
        d.rate_tenths=duration>=10000 ? static_cast<std::uint32_t>(std::min<std::uint64_t>(0xfffffffeu,misses*600000ull/duration)) : 0xffffffffu;
    }
    void receive_health(unsigned index, const std::shared_ptr<vsomeip::message> &msg) {
        auto p = msg->get_payload();
        demo_health::Message data;
        if (!p || !demo_health::decode(p->get_data(), p->get_length(), data)) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (!registered_) return;
        auto &node = state_.nodes[index];
        if(measurements_.observing(index) && measurement::Store::regressed(measurement_health_[index],data))
            measurements_.invalidate(measurement::Reason::Counter,Clock::now());
        measurement_health_[index]=data;
        node.health = std::max(std::uint32_t(data.cpu), std::uint32_t(data.ram));
        last_health_[index] = Clock::now();
        node.age_ms = 0;
        node.shared_mutex=data.shared_mutex;
        update_diagnostics(index,data,last_health_[index]);
        // CPU deadline misses, not RAM pressure or a held demo mutex, trigger
        // synthetic QM load mitigation. The policy records the initial budget
        // and restores it only after stable, fresh telemetry.
        if (index == 2) {
            const auto now = Clock::now();
            const auto key = controller::index(controller::Knob::DemoCpu);
            const auto decision = auto_policy_.health(data, now, enabled_ && state_.auto_enabled == 1,
                    node.available != 0,
                    node.statuses[key] == controller::Status::Ok);
            if (decision.action != controller_auto::Action::None) {
                controller::Command command;
                command.serial = 0x80000000u | (++auto_serial_ & 0x3fffffffu);
                command.target = controller::Target::Multimedia;
                command.knob = controller::Knob::DemoCpu;
                command.value = decision.to;
                command.status = controller::Status::Pending;
                pending_auto_serial_ = command.serial;
                pending_auto_at_ = now;
                queued_.push_back(command);
                std::cerr << "CONTROLLER AUTO: proposed "
                          << controller_auto::action_name(decision.action)
                          << " " << decision.from << " -> " << decision.to
                          << " CPU ms because "
                          << (decision.action == controller_auto::Action::Reduce
                              ? "measured CPU deadline overruns" : "90s stable CPU/RAM health")
                          << ", sample=" << data.sequence << '\n';
                cv_.notify_all();
            }
        }
    }
    void handle_measurement(const std::shared_ptr<vsomeip::message> &request) {
        const auto p=request->get_payload(); measurement::Request cmd;
        if(!p||!measurement::decode(p->get_data(),p->get_length(),cmd))return;
        const bool client=request->get_client()==MULTIMEDIA_CLIENT_ID;
        const bool reader=client||request->get_client()==RADIO_SERVICE_ID;
        measurement::Reply out;out.token=cmd.token;out.error=measurement::Error::Denied;
        if(reader){
            std::lock_guard<std::mutex> lock(mutex_);
            out=measurements_.request(cmd,Clock::now(),state_,measurement_health_,last_health_,
                registered_ && !pending_auto_serial_ && !manual_cpu_serial_ && guardian_.fresh(Clock::now()) && !guardian_.motion().emergency,client&&enabled_);
            if(cmd.op==measurement::Operation::Start && out.error==measurement::Error::None) measurement_mode_=guardian_.motion().mode;
        }
        // Encoding and transport never hold the Guardian's state lock.
        auto reply=vsomeip::runtime::get()->create_response(request);
        auto data=vsomeip::runtime::get()->create_payload();data->set_data(measurement::encode(out));
        reply->set_payload(data);app_->send(reply);
    }
    void handle_profile(const std::shared_ptr<vsomeip::message> &request) {
        using namespace demo_profiles;
        Packet in;
        auto p=request->get_payload();
        if(!p||!decode(p->get_data(),p->get_length(),in)) return;
        Packet out=in; out.data.clear(); out.status=Status::Denied;
        if(request->get_client()==MULTIMEDIA_CLIENT_ID && enabled_ &&
           in.status==Status::Pending && in.data.empty()) {
            bool ready=false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                ready=registered_ && state_.last.status!=Status::Pending && !pending_auto_serial_ && !manual_cpu_serial_;
                if(ready && in.op==Operation::Save) {
                    Config current=active();
                    ready=snapshot_values(state_,current);
                    if(ready) in.data=serialize(current);
                }
            }
            if(ready) {
                controller::Bytes result;
                std::lock_guard<std::mutex> lock(root_resources_mutex_);
                if(!controller_host_ipc::exchange(encode(in), result, controller_host_ipc::kSocket, 6000, kMaxPacket) ||
                   !decode(result.data(),result.size(),out) || out.serial!=in.serial || out.op!=in.op || out.name!=in.name) {
                    out=in; out.data.clear(); out.status=Status::Unavailable;
                }
            } else out.status=Status::Unavailable;
        }
        auto reply=vsomeip::runtime::get()->create_response(request);
        auto data=vsomeip::runtime::get()->create_payload();
        data->set_data(encode(out)); reply->set_payload(data); app_->send(reply);
    }
    void handle_client_request(const std::shared_ptr<vsomeip::message> &request) {
        controller::Command cmd;
        auto p = request->get_payload();
        if (!p || !controller::decode(p->get_data(), p->get_length(), cmd)) return;
        // Check routing-manager application ID in addition to explicit opt-in;
        // vsomeip client IDs are a demo guard, NOT cryptographic auth.
        if (request->get_client() != MULTIMEDIA_CLIENT_ID || !enabled_) {
            if (request->get_client() != MULTIMEDIA_CLIENT_ID)
                vsomeip_identity::denied("CONTROLLER", request->get_client(), MULTIMEDIA_CLIENT_ID);
            cmd.status = controller::Status::Denied;
        }
        else if (cmd.status != controller::Status::Pending ||
                 !cmd.serial || (cmd.serial & 0xc0000000u) || !controller::valid(cmd))
            cmd.status = controller::Status::Invalid;
        else {
            cmd.status = controller::Status::Pending;
            std::lock_guard<std::mutex> lock(mutex_);
            if (!registered_) {
                cmd.status = controller::Status::Unavailable;
            } else if (cmd.target == controller::Target::Controller) {
                // The local switch must never enter a resource-node array or
                // be forwarded to an agent. Reject a busy transition rather
                // than pretending to cancel an already sent CPU request.
                if (state_.last.status == controller::Status::Pending ||
                    pending_auto_serial_ || manual_cpu_serial_) {
                    cmd.status = controller::Status::Failed;
                } else {
                    if (state_.auto_enabled != cmd.value) {
                        measurements_.invalidate(measurement::Reason::Configuration,Clock::now());
                        state_.auto_enabled = cmd.value;
                        auto_policy_.no_fresh_health();
                        std::cerr << "CONTROLLER AUTO: manual " << (cmd.value ? "ON" : "OFF") << '\n';
                    }
                    cmd.status = controller::Status::Ok;
                    state_.last = cmd;
                }
            } else if (state_.last.status == controller::Status::Pending || queued_.size() >= 16 ||
                (cmd.target == controller::Target::Multimedia &&
                 cmd.knob == controller::Knob::DemoCpu &&
                 (auto_policy_.pending() != controller_auto::Action::None ||
                  manual_cpu_serial_ != 0))) {
                cmd.status = controller::Status::Failed;
            } else {
                if (cmd.target == controller::Target::Multimedia &&
                    cmd.knob == controller::Knob::DemoCpu) {
                    auto_policy_.manual_submitted(Clock::now());
                    manual_cpu_serial_ = cmd.serial;
                }
                pending_serial_[static_cast<unsigned>(cmd.target)][controller::index(cmd.knob)] = 0;
                measurements_.invalidate(measurement::Reason::Configuration,Clock::now());
                state_.last = cmd; pending_at_ = Clock::now();
                queued_.push_back(cmd); cv_.notify_all();
            }
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (cmd.status != controller::Status::Pending && cmd.status != controller::Status::Ok &&
                state_.last.status != controller::Status::Pending) state_.last = cmd;
        }
        auto reply = vsomeip::runtime::get()->create_response(request);
        auto bytes = vsomeip::runtime::get()->create_payload();
        bytes->set_data(controller::encode(cmd));
        reply->set_payload(bytes);
        app_->send(reply);
    }
    void receive_reply(const std::shared_ptr<vsomeip::message> &msg) {
        controller::Command cmd;
        auto p = msg->get_payload();
        controller::ResourceReply batch;
        if (p && msg->get_service() == CONTROLLER_AGENT_SERVICE_ID &&
            controller::decode_resource_reply(p->get_data(),p->get_length(),batch)) {
            if (batch.query.target != controller::Target::Multimedia) return;
            std::lock_guard<std::mutex> lock(mutex_);
            bool matched=false;
            for (unsigned k=0;k<3;++k) {
                if (!batch.query.serial || pending_serial_[2][k] != batch.query.serial) continue;
                pending_serial_[2][k] = 0; matched=true;
                state_.nodes[2].statuses[k] = batch.statuses[k];
                state_.nodes[2].values[k] = batch.statuses[k] == controller::Status::Ok ? batch.values[k] : 0xffffffffu;
            }
            if (matched) state_.nodes[2].parent_mask=batch.parent_mask;
            return;
        }
        if (!p || !controller::decode(p->get_data(), p->get_length(), cmd)) return;
        const auto target = static_cast<unsigned>(cmd.target);
        if (target == 0 || target >= state_.nodes.size()) return;
        const bool qm_cgroup = target == 2 && controller::index(cmd.knob) < 3;
        const vsomeip::service_t expected = qm_cgroup ? CONTROLLER_AGENT_SERVICE_ID : ids[target];
        if (msg->get_service() != expected) return;
        const unsigned key = controller::index(cmd.knob);
        if(key>=controller::knob_count(target) || (cmd.knob==controller::Knob::SharedMutex && cmd.status==controller::Status::Ok && cmd.value>2)) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if ((cmd.serial & 0xc0000000u) == 0x40000000u) { // GET serial
            if (pending_serial_[target][key] != cmd.serial) return;
            pending_serial_[target][key] = 0;
            state_.nodes[target].statuses[key] = cmd.status;
            state_.nodes[target].values[key] = cmd.status == controller::Status::Ok
                                                ? cmd.value : 0xffffffffu;
            if (target == 2 && key == controller::index(controller::Knob::DemoCpu) &&
                cmd.status == controller::Status::Ok)
                auto_policy_.observe(cmd.value);
            if (cmd.status != controller::Status::Ok)
                std::cerr << "CONTROLLER: GET " << controller::target_name(cmd.target)
                          << "/" << controller::knob_name(cmd.knob) << " => "
                          << controller::status_name(cmd.status) << '\n';
            return;
        }
        if (cmd.target == controller::Target::Multimedia &&
            cmd.knob == controller::Knob::DemoCpu &&
            pending_auto_serial_ == cmd.serial && pending_auto_serial_ != 0) {
            const auto kind = auto_policy_.pending();
            const auto prior = auto_policy_.current();
            const bool ok = cmd.status == controller::Status::Ok;
            auto_policy_.result(ok, cmd.value, Clock::now());
            pending_auto_serial_ = 0;
            pending_serial_[target][key] = 0; // discard a pre-SET GET
            state_.nodes[target].statuses[key] = ok ? controller::Status::Ok : cmd.status;
            state_.nodes[target].values[key] = ok ? cmd.value : 0xffffffffu;
            std::cerr << "CONTROLLER AUTO: " << controller_auto::action_name(kind)
                      << " " << prior << " -> " << cmd.value << " CPU ms "
                      << (ok ? "APPLIED" : controller::status_name(cmd.status))
                      << " (confirm next GET)\n";
            cv_.notify_all();
            return;
        }
        // Late or unrelated SET responses must not overwrite a newer value.
        if (!registered_ || cmd.serial == 0 || cmd.serial != state_.last.serial ||
            state_.last.status != controller::Status::Pending) return;
        if (cmd.target == controller::Target::Multimedia &&
            cmd.knob == controller::Knob::DemoCpu &&
            manual_cpu_serial_ == cmd.serial && manual_cpu_serial_ != 0) {
            auto_policy_.manual_result(cmd.status == controller::Status::Ok,
                                       cmd.value, Clock::now());
            manual_cpu_serial_ = 0;
            pending_serial_[target][key] = 0;
            std::cerr << "CONTROLLER AUTO: manual CPU budget " << cmd.value
                      << " ms => " << controller::status_name(cmd.status)
                      << "; baseline " << auto_policy_.baseline() << " ms\n";
        }
        if (cmd.status == controller::Status::Ok) {
            state_.nodes[target].values[key] = cmd.value;
            state_.nodes[target].statuses[key] = controller::Status::Ok;
        }
        if (cmd.serial != 0 && state_.last.serial == cmd.serial)
            state_.last = cmd;
    }
    void emit(const controller::Command &command) {
        vsomeip::service_t service = command.target == controller::Target::Multimedia &&
                (command.knob == controller::Knob::MemoryMax ||
                 command.knob == controller::Knob::CpuWeight ||
                 command.knob == controller::Knob::Affinity)
                    ? CONTROLLER_AGENT_SERVICE_ID
                    : ids[static_cast<unsigned>(command.target)];
        vsomeip::method_t method = service == CONTROLLER_AGENT_SERVICE_ID
                ? CONTROLLER_AGENT_APPLY_METHOD_ID : DEMO_TUNE_METHOD_ID;
        if (!service) return;
        auto req = vsomeip::runtime::get()->create_request();
        req->set_service(service);
        req->set_instance(1);
        req->set_method(method);
        auto payload = vsomeip::runtime::get()->create_payload();
        payload->set_data(controller::encode(command));
        req->set_payload(payload);
        app_->send(req);
    }
    void process(controller::Command cmd) {
        if ((cmd.serial & 0xc0000000u) == 0x80000000u) {
            // A queued automatic command may have expired while the worker
            // was blocked on a native agent. Do not send it after OFF or
            // after its timeout. Serialize the send with policy transitions.
            std::lock_guard<std::mutex> lock(mutex_);
            if (pending_auto_serial_ != cmd.serial || !state_.auto_enabled) return;
            if (registered_ && state_.nodes[2].available) { emit(cmd); return; }
            auto_policy_.result(false,0,Clock::now());
            pending_auto_serial_=0;
            state_.nodes[2].values[controller::index(controller::Knob::DemoCpu)]=0xffffffffu;
            state_.nodes[2].statuses[controller::index(controller::Knob::DemoCpu)]=controller::Status::Unavailable;
            return;
        }
        const auto key = controller::index(cmd.knob);
        if (cmd.target == controller::Target::Multimedia && key < 3) {
            bool agent;
            { std::lock_guard<std::mutex> lock(mutex_); agent = registered_ && agent_online_; }
            if (agent) {
                { std::lock_guard<std::mutex> lock(mutex_);
                  pending_serial_[2][key] = 0; }
                emit(cmd); return;
            }
            cmd.status = controller::Status::Unavailable;
        } else if (key < 3) {
            // No host systemd bus is mounted in the ipc_t container.
            // The native host agent alone is permitted to read / mutate units.
            std::lock_guard<std::mutex> resource_lock(root_resources_mutex_);
            controller::Command result;
            cmd.status = controller_host_ipc::request(cmd, result, controller_host_ipc::kSocket, 6000)
                       ? result.status : controller::Status::Unavailable;
            if (cmd.status == controller::Status::Ok) {
                cmd.value = result.value; // report the actually applied value
                std::lock_guard<std::mutex> lock(mutex_);
                auto &node = state_.nodes[static_cast<unsigned>(cmd.target)];
                node.values[key] = cmd.value;
                node.statuses[key] = controller::Status::Ok;
            }
        } else {
            const auto index = static_cast<unsigned>(cmd.target);
            bool online;
            { std::lock_guard<std::mutex> lock(mutex_); online = registered_ && state_.nodes[index].available != 0; }
            if (online) { emit(cmd); return; }
            cmd.status = controller::Status::Unavailable;
        }
        if (cmd.serial != 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (pending_auto_serial_ == cmd.serial) {
                auto_policy_.result(false, 0, Clock::now());
                pending_auto_serial_ = 0;
                auto &node = state_.nodes[static_cast<unsigned>(controller::Target::Multimedia)];
                node.statuses[controller::index(controller::Knob::DemoCpu)] = cmd.status;
                node.values[controller::index(controller::Knob::DemoCpu)] = 0xffffffffu;
            }
            if (manual_cpu_serial_ == cmd.serial) {
                auto_policy_.manual_result(false, 0, Clock::now());
                manual_cpu_serial_ = 0;
            }
            if (state_.last.serial == cmd.serial)
                state_.last = cmd;
        }
    }
    void poll_root_resources() {
        for (const auto t : {controller::Target::Qm, controller::Target::Engine,
                             controller::Target::Sensors}) {
            std::lock_guard<std::mutex> resource_lock(root_resources_mutex_);
            controller::ResourceQuery query{1,t};
            controller::ResourceReply reply;
            const bool connected = controller_host_ipc::request(query,reply);
            std::lock_guard<std::mutex> lock(mutex_);
            auto &node = state_.nodes[static_cast<unsigned>(t)];
            node.parent_mask=connected?reply.parent_mask:0xffffffffu;
            bool any_ok = false;
            for (unsigned key=0;key<3;++key) {
                const auto status = connected ? reply.statuses[key] : controller::Status::Unavailable;
                node.values[key] = status == controller::Status::Ok ? reply.values[key] : 0xffffffffu;
                node.statuses[key] = status;
                any_ok |= status == controller::Status::Ok;
            }
            if (t == controller::Target::Qm) {
                node.available = any_ok;
                node.health = any_ok ? 1u : 4u;
                node.age_ms = any_ok ? 0u : 0xffffffffu;
                last_health_[0] = any_ok ? Clock::now() : Clock::time_point{};
            }
        }
    }
    void poll_remote_resources() {
        controller::ResourceQuery query;
        query.target = controller::Target::Multimedia;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!registered_ || !agent_online_) return;
            if (state_.last.status == controller::Status::Pending &&
                state_.last.target == query.target && controller::index(state_.last.knob) < 3) return;
            for (unsigned k=0;k<3;++k) if (pending_serial_[2][k]) return;
            query.serial = 0x40000000u | (++next_probe_serial_ & 0x3fffffffu);
            for (unsigned k=0;k<3;++k) {
                pending_serial_[2][k] = query.serial;
                poll_pending_at_[2][k] = Clock::now();
                // Keep last confirmed value visible until timeout/reply.
            }
        }
        auto req = vsomeip::runtime::get()->create_request();
        req->set_service(CONTROLLER_AGENT_SERVICE_ID); req->set_instance(1);
        req->set_method(CONTROLLER_AGENT_APPLY_METHOD_ID);
        auto payload = vsomeip::runtime::get()->create_payload();
        payload->set_data(controller::encode(query)); req->set_payload(payload); app_->send(req);
    }
    void poll_remote_values() {
        for (unsigned target=1; target<4; ++target)
            for (unsigned key=3; key<controller::knob_count(target); ++key)
                poll_one(static_cast<controller::Target>(target),controller::knob_at(key));
    }
    void poll_one(controller::Target target, controller::Knob knob) {
        const unsigned idx = static_cast<unsigned>(target), key = controller::index(knob);
        controller::Command cmd;
        cmd.target = target;
        cmd.knob = knob;
        cmd.status = controller::Status::Unknown;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const bool online = registered_ && (key < 3 ? agent_online_ : state_.nodes[idx].available != 0);
            if (!online) {
                state_.nodes[idx].values[key] = 0xffffffffu;
                state_.nodes[idx].statuses[key] = controller::Status::Unavailable;
                pending_serial_[idx][key] = 0;
                return;
            }
            if (pending_serial_[idx][key] != 0) return;
            if (state_.last.status == controller::Status::Pending && state_.last.target == target &&
                state_.last.knob == knob) return;
            // Do not issue a GET that can race with an in-flight CPU SET.
            if (idx == 2 && key == controller::index(controller::Knob::DemoCpu) &&
                (pending_auto_serial_ || manual_cpu_serial_)) return;
            // 0x40000000 disambiguates probe responses from writes (0x8...).
            cmd.serial = 0x40000000u | (++next_probe_serial_ & 0x3fffffffu);
            pending_serial_[idx][key] = cmd.serial;
            poll_pending_at_[idx][key] = Clock::now();
            // Preserve a confirmed value while a refresh is outstanding.
            if (state_.nodes[idx].statuses[key] != controller::Status::Ok)
                state_.nodes[idx].statuses[key] = controller::Status::Pending;
        }
        emit(cmd);
    }
    void observe_systemd() {
        const auto interval = std::chrono::seconds(std::max(5u,
            demo_profiles::active().poll_seconds));
        std::unique_lock<std::mutex> lock(mutex_);
        // Root resource observation uses the private local helper, not SOME/IP.
        std::cerr << "CONTROLLER: local resource observation started\n";
        while (running_) {
            lock.unlock();
            poll_root_resources();
            poll_remote_resources();
            lock.lock();
            cv_.wait_for(lock, interval, [&] { return !running_; });
        }
    }
    void observe_demo_values() {
        std::unique_lock<std::mutex> lock(mutex_);
        while (running_) {
            if (registered_) { lock.unlock(); poll_remote_values(); lock.lock(); }
            cv_.wait_for(lock,std::chrono::seconds(5),[&] { return !running_; });
        }
    }
    void dispatch_commands() {
        std::unique_lock<std::mutex> lock(mutex_);
        while (running_) {
            cv_.wait(lock,[&] { return !running_ || (registered_ && !queued_.empty()); });
            if (!running_) break;
            const auto cmd = queued_.front(); queued_.pop_front();
            lock.unlock(); process(cmd); lock.lock();
        }
    }
    void loop() {
        std::unique_lock<std::mutex> lock(mutex_);
        // Maintain local state even before first registration.
        while (running_) {
            const auto now = Clock::now();
            if (last_health_[0] != Clock::time_point{})
                state_.nodes[0].age_ms = static_cast<std::uint32_t>(std::min<std::int64_t>(0xfffffffeLL,
                    std::chrono::duration_cast<std::chrono::milliseconds>(now-last_health_[0]).count()));
            if (state_.last.status == controller::Status::Pending &&
                now - pending_at_ > std::chrono::seconds(10))
                state_.last.status = controller::Status::Unavailable;
            for (unsigned i=1; i<4; ++i) {
                auto &node = state_.nodes[i];
                if (last_health_[i] == Clock::time_point{}) continue;
                const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now - last_health_[i]).count();
                node.age_ms = static_cast<std::uint32_t>(std::min<std::int64_t>(age, 0xfffffffeLL));
                if (age > 4000 || !node.available) {
                    node.health = 4;
                    node.cpu=controller::CpuDiagnostics{}; node.shared_mutex={}; windows_[i].clear(); window_seen_[i]=false;
                    if (i == 2) auto_policy_.no_fresh_health();
                }
            }
            if (pending_auto_serial_ &&
                now - pending_auto_at_ >= std::chrono::seconds(4)) {
                std::cerr << "CONTROLLER AUTO: "
                          << controller_auto::action_name(auto_policy_.pending())
                          << " response TIMEOUT; suppressing further action until a fresh GET\n";
                pending_auto_serial_ = 0;
                auto_policy_.result(false, 0, now, true);
                auto &cpu = state_.nodes[2];
                cpu.values[controller::index(controller::Knob::DemoCpu)] = 0xffffffffu;
                cpu.statuses[controller::index(controller::Knob::DemoCpu)] = controller::Status::Unknown;
                pending_serial_[2][controller::index(controller::Knob::DemoCpu)] = 0;
            }
            if (manual_cpu_serial_ && state_.last.serial == manual_cpu_serial_ &&
                now - pending_at_ >= std::chrono::seconds(10)) {
                auto_policy_.manual_result(false, 0, now);
                manual_cpu_serial_ = 0;
            }
            for (unsigned t=1; t<4; ++t) for (unsigned k=0; k<controller::knob_count(t); ++k) {
                if (pending_serial_[t][k] &&
                    now - poll_pending_at_[t][k] >= std::chrono::seconds(4)) {
                    pending_serial_[t][k] = 0;
                    state_.nodes[t].values[k] = 0xffffffffu;
                    state_.nodes[t].statuses[k] = controller::Status::Timeout;
                    if (k<3) state_.nodes[t].parent_mask=0xffffffffu;
                    std::cerr << "CONTROLLER: GET "
                              << controller::target_name(static_cast<controller::Target>(t))
                              << "/" << controller::knob_name(controller::knob_at(k))
                              << " => TIMEOUT\n";
                }
            }
            state_.automatic = auto_policy_.reductions();
            state_.auto_restores = auto_policy_.restores();
            state_.auto_baseline = auto_policy_.baseline();
            state_.auto_current = auto_policy_.current();
            state_.auto_pending = static_cast<std::uint32_t>(auto_policy_.pending());
            state_.auto_last_reason = static_cast<std::uint32_t>(auto_policy_.last_reason());
            state_.auto_last_from = auto_policy_.last_from();
            state_.auto_last_to = auto_policy_.last_to();
            measurements_.tick(now,state_,measurement_health_,last_health_,registered_&&guardian_.fresh(now)&&!guardian_.motion().emergency);
            state_.sequence++;
            if (registered_) {
                auto data = controller::encode(state_);
                lock.unlock();
                auto payload = vsomeip::runtime::get()->create_payload();
                payload->set_data(data);
                app_->notify(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                             CONTROLLER_STATUS_EVENT_ID, payload, true);
                lock.lock();
            }
            cv_.wait_for(lock, std::chrono::seconds(1), [&] {
                return !running_;
            });
        }
    }
    std::shared_ptr<vsomeip::application> app_;
    const bool enabled_;
    std::mutex mutex_, root_resources_mutex_;
    std::condition_variable cv_;
    bool registered_ = false, running_ = true, agent_online_ = false;
    controller::Snapshot state_;
    measurement::Store measurements_;
    drive::Mode measurement_mode_=drive::Mode::Parking;
    measurement::Health measurement_health_{};
    std::array<Clock::time_point,4> last_health_{};
    std::array<std::deque<WindowCount>,4> windows_{};
    std::array<bool,4> window_seen_{};
    std::array<std::uint32_t,4> window_sequences_{};
    std::array<Clock::time_point,4> window_times_{};
    std::deque<controller::Command> queued_;
    drive::Guardian guardian_;
    std::uint32_t parking_sequence_=0;
    drive::Command engine_command_;
    std::uint32_t engine_serial_=0;
    bool drive_pending_=false,drive_sent_=false;
    Clock::time_point drive_sent_at_{};
    Clock::time_point pending_at_{};
    controller_auto::Policy auto_policy_;
    std::uint32_t pending_auto_serial_ = 0;
    std::uint32_t manual_cpu_serial_ = 0;
    Clock::time_point pending_auto_at_{};
    unsigned auto_serial_ = 0;
    unsigned next_probe_serial_ = 0;
    std::array<std::array<std::uint32_t,8>,4> pending_serial_{};
    std::array<std::array<Clock::time_point,8>,4> poll_pending_at_{};
};
} // namespace
int main() {
    Controller controller;
    if (!controller.init()) {
        std::cerr << "CONTROLLER: unable to initialize SOME/IP\n";
        return 1;
    }
    std::signal(SIGTERM, on_signal);
    std::signal(SIGINT, on_signal);
    std::thread signal_watcher([&] {
        while (!signal_stop.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        controller.stop();
    });
    controller.start();
    signal_stop.store(true);
    signal_watcher.join();
    return 0;
}
