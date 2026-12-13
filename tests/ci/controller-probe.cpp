// Read-only SOME/IP client for CI. Use the same application identity and
// ATS1 and Engine mode/hold fields as multimedia-client. Never issue SET.
#include "services.hpp"
#include "demo-modes.hpp"
#include "drive-protocol.hpp"
#include "demo-profiles.hpp"
#include "vsomeip-identity.hpp"
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <set>
#include <thread>

int main() {
    const auto &profile = demo_profiles::active();
    auto app = vsomeip::runtime::get()->create_application("Multimedia client");
    if (!app || !vsomeip_identity::init(app, MULTIMEDIA_CLIENT_ID)) return 1;
    std::mutex mutex;
    std::condition_variable cv;
    bool passed = false;
    bool engine_parked = false, parking_hold = false;
    unsigned consecutive = 0, motion_parked = 0;
    std::uint32_t motion_sequence = 0;
    std::uint32_t previous = 0;
    bool seen = false;
    app->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
        CONTROLLER_STATUS_EVENT_ID, [&](const std::shared_ptr<vsomeip::message> &msg) {
            auto payload = msg->get_payload();
            controller::Snapshot s;
            if (!payload || !controller::decode_snapshot(payload->get_data(), payload->get_length(), s)) {
                std::cerr << "CI: invalid controller snapshot\n";
                return;
            }
            std::lock_guard<std::mutex> lock(mutex);
            if (seen && s.sequence == previous) return;
            seen = true;
            previous = s.sequence;
            const auto expected_auto = profile.tuning_enabled && profile.auto_load_enabled ? 1u : 0u;
            const auto &engine = s.nodes[static_cast<unsigned>(controller::Target::Engine)];
            const auto cpu_key = controller::index(controller::Knob::DemoCpu);
            bool ok = s.auto_enabled == expected_auto && engine.statuses[cpu_key] == controller::Status::Ok &&
                      engine.values[cpu_key] == profile.get(controller::Target::Engine,controller::Knob::DemoCpu);
            std::cout << "CI: automatic load=" << s.auto_enabled << " expected=" << expected_auto
                      << " Engine CPU ms=" << engine.values[cpu_key] << " expected="
                      << profile.get(controller::Target::Engine,controller::Knob::DemoCpu) << '\n';
            for (unsigned i = 0; i < controller::kNodeCount; ++i) {
                const auto &n = s.nodes[i];
                bool node_ok = n.available && n.age_ms < (i == 0 ? profile.poll_seconds*1000u+10000u : 4000u) && n.health >= 1 && n.health <= 2;
                std::cout << "CI: " << controller::target_name(static_cast<controller::Target>(i))
                          << " available=" << n.available << " health=" << n.health << " age=" << n.age_ms;
                for (unsigned k = 0; k < 3; ++k) {
                    const auto status = n.statuses[k];
                    std::cout << " " << controller::knob_name(static_cast<controller::Knob>(k+1))
                              << "=" << controller::status_name(status) << ":" << n.values[k];
                    node_ok = node_ok && status == controller::Status::Ok && n.values[k] != 0xffffffffu;
                }
                if (i==static_cast<unsigned>(controller::Target::Engine) ||
                    i==static_cast<unsigned>(controller::Target::Multimedia)) {
                    const auto key=controller::index(controller::Knob::SharedMutex);
                    node_ok = node_ok && n.cpu.window_valid && n.cpu.period_ms>0 &&
                        n.statuses[key]==controller::Status::Ok &&
                        n.values[key]==profile.get(static_cast<controller::Target>(i),controller::Knob::SharedMutex) &&
                        n.shared_mutex.valid && n.shared_mutex.available;
                    std::cout << " shared_mutex=" << n.values[key] << " mapping=" << n.shared_mutex.available;
                    // Validate the effective kernel affinity via the partition-local
                    // resource agents, not merely the static Quadlet directive.
                    const auto configured = profile.values[i][2];
                    const auto demo_cpu_mask = configured ? configured : n.parent_mask;
                    const auto mask = n.values[controller::index(controller::Knob::Affinity)];
                    if (mask != demo_cpu_mask || n.cpu.period_ms != profile.period(static_cast<controller::Target>(i)) ||
                        n.cpu.deadline_ms != profile.deadline(static_cast<controller::Target>(i))) {
                        std::cout << " expected-affinity=" << demo_cpu_mask;
                        node_ok = false;
                    }
                }
                std::cout << '\n';
                ok = ok && node_ok;
            }
            std::cout << std::flush;
            // Require multiple different valid snapshots; demo degradation is
            // intentional, and not a failure of telemetry or resource access.
            consecutive = ok ? consecutive + 1 : 0;
            if (consecutive >= 2) cv.notify_all();
        });
    app->request_event(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
        CONTROLLER_STATUS_EVENT_ID, std::set<vsomeip::eventgroup_t>{CONTROLLER_EVENTGROUP_ID},
        vsomeip::event_type_e::ET_FIELD);
    app->subscribe(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID, CONTROLLER_EVENTGROUP_ID);
    app->request_service(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID);
    // Check the actual initial Engine fields after QM comes back, not just
    // the local startup log. The probe must never release the parking hold.
    app->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
        ENGINE_MODE_EVENT_ID, [&](const std::shared_ptr<vsomeip::message> &msg) {
            const auto payload = msg->get_payload();
            std::lock_guard<std::mutex> lock(mutex);
            engine_parked = payload && payload->get_length() == 4 &&
                payload_get_arg(payload) == static_cast<std::uint32_t>(demo_modes::EngineMode::Parking);
            cv.notify_all();
        });
    app->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
        ENGINE_PARKING_HOLD_EVENT_ID, [&](const std::shared_ptr<vsomeip::message> &msg) {
            const auto payload = msg->get_payload();
            std::lock_guard<std::mutex> lock(mutex);
            parking_hold = payload && payload->get_length() == 4 && payload_get_arg(payload) == 1;
            cv.notify_all();
        });
    const std::set<vsomeip::eventgroup_t> engine_mode_group{ENGINE_MODE_EVENTGROUP_ID};
    app->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
        ENGINE_MODE_EVENT_ID, engine_mode_group, vsomeip::event_type_e::ET_FIELD);
    app->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
        ENGINE_PARKING_HOLD_EVENT_ID, engine_mode_group, vsomeip::event_type_e::ET_FIELD);
    app->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MODE_EVENTGROUP_ID);
    app->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
        ENGINE_MOTION_EVENT_ID, [&](const std::shared_ptr<vsomeip::message> &msg) {
            const auto payload = msg->get_payload(); drive::Motion motion;
            if (!payload || !drive::decode_motion(payload->get_data(),payload->get_length(),motion)) return;
            std::lock_guard<std::mutex> lock(mutex);
            if (motion_sequence && !drive::newer(motion.sequence,motion_sequence)) return;
            motion_sequence=motion.sequence;
            motion_parked=(motion.mode==drive::Mode::Parking && motion.stopped && !motion.emergency)
                ? motion_parked+1 : 0;
            cv.notify_all();
        });
    app->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID,
        std::set<vsomeip::eventgroup_t>{ENGINE_MOTION_EVENTGROUP_ID},vsomeip::event_type_e::ET_FIELD);
    app->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
    app->request_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
    std::thread worker([&] { app->start(); });
    {
        std::unique_lock<std::mutex> lock(mutex);
        passed = cv.wait_for(lock, std::chrono::seconds(150), [&] {
            return consecutive >= 2 && engine_parked && parking_hold && motion_parked>=2;
        });
        std::cout << "CI: Engine Parking=" << engine_parked << " hold=" << parking_hold
                  << " valid zero-speed motion samples=" << motion_parked
                  << " valid controller snapshots=" << consecutive << '\n' << std::flush;
    }
    app->stop();
    worker.join();
    if (!passed) { std::cerr << "CI: resource snapshots or Engine Parking/hold/zero speed not verified before deadline\n"; return 1; }
    std::cout << "CI: controller resource/health smoke test passed\n";
    return 0;
}
