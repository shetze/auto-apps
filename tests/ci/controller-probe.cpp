// Read-only SOME/IP client for CI. Use the same application identity and
// ATC4 field as multimedia-client, but never issue tuning commands.
#include "services.hpp"
#include "vsomeip-identity.hpp"
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <set>
#include <thread>

int main() {
    auto app = vsomeip::runtime::get()->create_application("Multimedia client");
    if (!app || !vsomeip_identity::init(app, MULTIMEDIA_CLIENT_ID)) return 1;
    std::mutex mutex;
    std::condition_variable cv;
    bool passed = false;
    unsigned consecutive = 0;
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
            bool ok = true;
            for (unsigned i = 0; i < controller::kNodeCount; ++i) {
                const auto &n = s.nodes[i];
                bool node_ok = n.available && n.age_ms < (i == 0 ? 25000u : 4000u) && n.health >= 1 && n.health <= 2;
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
                    node_ok = node_ok && n.cpu.window_valid && n.cpu.period_ms>0;
                    // Validate the effective kernel affinity via the partition-local
                    // resource agents, not merely the static Quadlet directive.
                    constexpr std::uint32_t demo_cpu_mask = 0x2u;
                    const auto mask = n.values[controller::index(controller::Knob::Affinity)];
                    if (mask != demo_cpu_mask) {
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
            if (consecutive >= 2) { passed = true; cv.notify_all(); }
        });
    app->request_event(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
        CONTROLLER_STATUS_EVENT_ID, std::set<vsomeip::eventgroup_t>{CONTROLLER_EVENTGROUP_ID},
        vsomeip::event_type_e::ET_FIELD);
    app->subscribe(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID, CONTROLLER_EVENTGROUP_ID);
    app->request_service(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID);
    std::thread worker([&] { app->start(); });
    {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait_for(lock, std::chrono::seconds(150), [&] { return passed; });
    }
    app->stop();
    worker.join();
    if (!passed) { std::cerr << "CI: no valid resource snapshots before deadline\n"; return 1; }
    std::cout << "CI: controller resource/health smoke test passed\n";
    return 0;
}
