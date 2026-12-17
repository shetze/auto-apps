#define _XOPEN_SOURCE_EXTENDED 1

#include <ncursesw/curses.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <clocale>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>
#include <iomanip>
#include <climits>
#include <map>
#include <utility>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <set>
#include <string>
#include <thread>
#include <unistd.h>

#include <vsomeip/vsomeip.hpp>

#include "mm-client-state.hpp"
#include "mm-client-load.hpp"
#include "mm-client-load-keys.hpp"
#include "mm-video-client.hpp"
#include "sensors-client-state.hpp"
#include "services.hpp"
#include "vsomeip-identity.hpp"
#include "demo-health.hpp"
#include "demo-modes.hpp"
#include "controller-ui-state.hpp"
#include "controller-profile-ui.hpp"
#include "controller-dirty-state.hpp"
#include "controller-auth.hpp"
#include "drive-protocol.hpp"
#include "parking-protocol.hpp"
#include "demo-runner.hpp"
#include "measurement-client.hpp"
#include "mm-slide-client.hpp"
#include "mm-input-status.hpp"
#include "fast-warning.hpp"

namespace {

using mm_ui::Availability;
using mm_ui::ClientState;
using mm_ui::Communication;
using mm_ui::Direction;
using mm_ui::Evidence;
using mm_ui::Health;
using mm_ui::ServiceStatus;
using mm_ui::StyledText;
using mm_ui::TextColor;

constexpr int kRefreshMs = 100;
constexpr int kCameraRefreshMs = 33; // allows up to 30fps camera display
constexpr int kMonitorMinRows = 17;
constexpr int kMonitorMinCols = controller_ui::kTableMinCols;

std::shared_ptr<vsomeip::application> app;
std::mutex state_mutex;
ClientState state;
mm_stream::Inbox video_inbox;
mm_slide::Inbox slide_inbox;
measurement::Inbox measurement_inbox;
std::mutex sensors_mutex;
sensors::ClientView sensor_view;
std::mutex controller_mutex;
controller::Snapshot controller_state;
controller_ui::DirtyState controller_changes;
demo_profiles::Packet controller_profile_reply;
bool controller_profile_seen = false;
bool controller_online = false;
std::vector<drive::Command> drive_replies;
bool drive_link_lost=false;
bool controller_seen = false;
parking::Report parking_report;
drive::Lease::Time parking_received_at{};
std::chrono::steady_clock::time_point controller_received_at{};
std::atomic<bool> running{true};

// SOME/IP callbacks never call ncurses: the UI thread owns the terminal.
template <typename F>
void update_state(F update) {
    std::lock_guard<std::mutex> lock(state_mutex);
    update(state);
}

void on_volume_message(const std::shared_ptr<vsomeip::message> &event) {
    const std::uint32_t value = get_arg0(event);
    update_state([&](ClientState &s) { s.volume_event(value); });
}

void on_song_message(const std::shared_ptr<vsomeip::message> &event) {
    const std::string value = get_arg0_string(event);
    update_state([&](ClientState &s) { s.title_event(value); });
}

void on_artist_message(const std::shared_ptr<vsomeip::message> &event) {
    const std::string value = get_arg0_string(event);
    update_state([&](ClientState &s) { s.artist_event(value); });
}

void on_station_message(const std::shared_ptr<vsomeip::message> &event) {
    const std::string value = get_arg0_string(event);
    update_state([&](ClientState &s) {
        s.station_event(value, RADIO_RAM_FAILURE_MARKER);
    });
}

void on_radio_availability(vsomeip::service_t, vsomeip::instance_t, bool available) {
    update_state([&](ClientState &s) { s.radio_availability(available); });
}

void on_engine_availability(vsomeip::service_t, vsomeip::instance_t, bool available) {
    update_state([&](ClientState &s) { s.engine_availability(available); });
    if (!available) {std::lock_guard<std::mutex> lock(controller_mutex);drive_link_lost=true;}
}

void on_engine_motion_event(const std::shared_ptr<vsomeip::message> &event) {
    const auto payload=event->get_payload(); drive::Motion motion;
    if (!payload || !drive::decode_motion(payload->get_data(),payload->get_length(),motion)) return;
    update_state([&](ClientState &s) { s.motion_event(motion,std::chrono::steady_clock::now()); });
}

void on_radio_health_event(const std::shared_ptr<vsomeip::message> &event) {
    const auto payload = event->get_payload();
    if (!payload)
        return;
    demo_health::Message message;
    if (!demo_health::decode(payload->get_data(), payload->get_length(), message))
        return;
    update_state([&](ClientState &s) { s.radio_health_event(message); });
}

void on_sensor_availability(vsomeip::service_t, vsomeip::instance_t, bool available) {
    std::lock_guard<std::mutex> lock(sensors_mutex);
    sensor_view.availability(available);
    update_state([&](ClientState &s) { s.sensor_availability(available); });
}

void on_sensor_status(const std::shared_ptr<vsomeip::message> &event) {
    const auto payload = event->get_payload();
    sensors::CameraStatus status;
    if (!payload || !sensors::decode(payload->get_data(), payload->get_length(), status))
        return;
    std::lock_guard<std::mutex> lock(sensors_mutex);
    if (sensor_view.status(status, std::chrono::steady_clock::now()))
        update_state([&](ClientState &s) { s.sensor_message_event(); });
}

void on_sensor_frame(const std::shared_ptr<vsomeip::message> &event) {
    const auto payload = event->get_payload();
    sensors::CameraFrame frame;
    if (!payload || !sensors::decode(payload->get_data(), payload->get_length(), frame))
        return;
    std::lock_guard<std::mutex> lock(sensors_mutex);
    if (sensor_view.frame(std::move(frame), std::chrono::steady_clock::now()))
        update_state([&](ClientState &s) { s.sensor_message_event(); });
}

void on_sensor_ultrasonic(const std::shared_ptr<vsomeip::message> &event) {
    const auto payload = event->get_payload();
    sensors::Ultrasonic ranges;
    if (!payload || !sensors::decode(payload->get_data(), payload->get_length(), ranges))
        return;
    std::lock_guard<std::mutex> lock(sensors_mutex);
    if (sensor_view.ultrasonic(ranges, std::chrono::steady_clock::now()))
        update_state([&](ClientState &s) { s.sensor_message_event(); });
}

void on_sensor_health_event(const std::shared_ptr<vsomeip::message> &event) {
    const auto payload = event->get_payload();
    if (!payload)
        return;
    demo_health::Message message;
    if (!demo_health::decode(payload->get_data(), payload->get_length(), message))
        return;
    update_state([&](ClientState &s) { s.sensors_health_event(message); });
}

void on_engine_health_event(const std::shared_ptr<vsomeip::message> &event) {
    const auto payload = event->get_payload();
    if (!payload)
        return;
    demo_health::Message message;
    if (!demo_health::decode(payload->get_data(), payload->get_length(), message))
        return;
    update_state([&](ClientState &s) { s.engine_health_event(message); });
}

void on_controller_availability(vsomeip::service_t, vsomeip::instance_t, bool online) {
    std::lock_guard<std::mutex> lock(controller_mutex);
    controller_online = online;
    if (!online) { controller_seen = false; controller_profile_seen=false; drive_link_lost=true; drive_replies.clear(); parking_report={}; parking_received_at={}; }
}
void on_controller_status(const std::shared_ptr<vsomeip::message> &msg) {
    auto payload = msg->get_payload();
    controller::Snapshot snapshot;
    if (!payload || !controller::decode_snapshot(payload->get_data(), payload->get_length(), snapshot))
        return;
    std::lock_guard<std::mutex> lock(controller_mutex);
    controller_changes.observe(snapshot.last);
    controller_state = snapshot;
    controller_seen = true;
    controller_received_at = std::chrono::steady_clock::now();
}
void on_controller_response(const std::shared_ptr<vsomeip::message> &msg) {
    controller::Command answer;
    auto payload = msg->get_payload();
    if (!payload || !controller::decode(payload->get_data(), payload->get_length(), answer))
        return;
    std::lock_guard<std::mutex> lock(controller_mutex);
    const bool matched=controller_changes.observe(answer);
    if (matched && answer.target==controller::Target::Controller &&
        answer.knob==controller::Knob::AutoLoad && answer.status==controller::Status::Ok && answer.value<=1)
        controller_state.auto_enabled=answer.value;
    // An immediate PENDING reply may arrive after the final status event.
    if (!(answer.status==controller::Status::Pending &&
          controller_state.last.serial==answer.serial &&
          controller_state.last.status!=controller::Status::Pending))
        controller_state.last = answer;
}
bool send_controller_tune(controller::Command cmd) {
    {
        std::lock_guard<std::mutex> lock(controller_mutex);
        if (!controller_online || !controller_seen || !controller_state.tuning_enabled ||
            std::chrono::steady_clock::now()-controller_received_at>std::chrono::seconds(4) ||
            !controller_changes.begin(cmd, controller_state, controller_ui::DirtyState::Clock::now()))
            return false;
    }
    auto request = vsomeip::runtime::get()->create_request();
    request->set_service(CONTROLLER_SERVICE_ID);
    request->set_instance(CONTROLLER_INSTANCE_ID);
    request->set_method(CONTROLLER_SET_METHOD_ID);
    auto payload = vsomeip::runtime::get()->create_payload();
    payload->set_data(controller::encode(cmd));
    request->set_payload(payload);
    app->send(request);
    return true;
}
void on_controller_profile(const std::shared_ptr<vsomeip::message> &msg) {
    demo_profiles::Packet answer;
    auto payload=msg->get_payload();
    if(!payload||!demo_profiles::decode(payload->get_data(),payload->get_length(),answer))return;
    std::lock_guard<std::mutex> lock(controller_mutex);
    controller_profile_reply=std::move(answer); controller_profile_seen=true;
}
void send_controller_profile(const demo_profiles::Packet &packet) {
    auto request=vsomeip::runtime::get()->create_request();
    request->set_service(CONTROLLER_SERVICE_ID);request->set_instance(CONTROLLER_INSTANCE_ID);
    request->set_method(CONTROLLER_PROFILE_METHOD_ID);
    auto payload=vsomeip::runtime::get()->create_payload();
    payload->set_data(demo_profiles::encode(packet));request->set_payload(payload);app->send(request);
}
void on_drive_response(const std::shared_ptr<vsomeip::message> &msg) {
    const auto payload=msg->get_payload(); drive::Command answer;
    if (!payload || !drive::decode(payload->get_data(),payload->get_length(),answer)) return;
    std::lock_guard<std::mutex> lock(controller_mutex);
    if (drive_replies.size()<32) drive_replies.push_back(answer);
}
void send_drive(const drive::Command &cmd) {
    auto req=vsomeip::runtime::get()->create_request();
    req->set_service(CONTROLLER_SERVICE_ID); req->set_instance(CONTROLLER_INSTANCE_ID);
    req->set_method(CONTROLLER_DRIVE_METHOD_ID);
    auto payload=vsomeip::runtime::get()->create_payload();
    payload->set_data(drive::encode(cmd)); req->set_payload(payload); app->send(req);
}
void on_parking_report(const std::shared_ptr<vsomeip::message> &msg) {
    const auto p=msg->get_payload(); parking::Report r;
    if(!p||!parking::decode(p->get_data(),p->get_length(),r)) return;
    std::lock_guard<std::mutex> lock(controller_mutex);
    if(controller_online && (!parking_report.sequence || drive::newer(r.sequence,parking_report.sequence))) {
        parking_report=r; parking_received_at=drive::Lease::Clock::now();
    }
}
void send_measurement(const measurement::Request &q) {
    auto request=vsomeip::runtime::get()->create_request();request->set_service(CONTROLLER_SERVICE_ID);
    request->set_instance(CONTROLLER_INSTANCE_ID);request->set_method(CONTROLLER_MEASUREMENT_METHOD_ID);
    auto data=vsomeip::runtime::get()->create_payload();data->set_data(measurement::encode(q));request->set_payload(data);app->send(request);
}
void on_measurement_reply(const std::shared_ptr<vsomeip::message> &message){
    const auto p=message->get_payload();measurement::Reply r;
    if(p&&measurement::decode(p->get_data(),p->get_length(),r))measurement_inbox.receive(std::move(r));
}
void send_slide(const mm_slide::Request &q){
    auto request=vsomeip::runtime::get()->create_request();request->set_service(RADIO_SERVICE_ID);
    request->set_instance(RADIO_INSTANCE_ID);request->set_method(RADIO_SLIDE_METHOD_ID);
    auto data=vsomeip::runtime::get()->create_payload();data->set_data(mm_slide::encode(q));request->set_payload(data);app->send(request);
}
void on_slide_reply(const std::shared_ptr<vsomeip::message> &message){
    const auto p=message->get_payload();if(!p)return;
    mm_stream::Frame frame;mm_slide::Failure failure;
    if(mm_stream::decode(p->get_data(),p->get_length(),frame))slide_inbox.receive(std::move(frame));
    else if(mm_slide::decode(p->get_data(),p->get_length(),failure))slide_inbox.receive(failure);
}
void request_controller_events() {
    app->register_message_handler(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID,CONTROLLER_MEASUREMENT_METHOD_ID,on_measurement_reply);
    app->register_availability_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                                       on_controller_availability);
    app->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
            CONTROLLER_STATUS_EVENT_ID, on_controller_status);
    app->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
            CONTROLLER_DRIVE_METHOD_ID, on_drive_response);
    app->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
            CONTROLLER_SET_METHOD_ID, on_controller_response);
    app->register_message_handler(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
            CONTROLLER_PROFILE_METHOD_ID, on_controller_profile);
    app->request_event(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
            CONTROLLER_STATUS_EVENT_ID,
            std::set<vsomeip::eventgroup_t>{CONTROLLER_EVENTGROUP_ID},
            vsomeip::event_type_e::ET_FIELD);
    app->subscribe(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID, CONTROLLER_EVENTGROUP_ID);
    app->register_message_handler(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID,CONTROLLER_PARKING_EVENT_ID,on_parking_report);
    app->request_event(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID,CONTROLLER_PARKING_EVENT_ID,
        std::set<vsomeip::eventgroup_t>{CONTROLLER_PARKING_EVENTGROUP_ID},vsomeip::event_type_e::ET_FIELD);
    app->subscribe(CONTROLLER_SERVICE_ID,CONTROLLER_INSTANCE_ID,CONTROLLER_PARKING_EVENTGROUP_ID);
    app->request_service(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID);
}

void send_video_command(const mm_stream::Command &command) {
    auto request=vsomeip::runtime::get()->create_request();
    request->set_service(RADIO_SERVICE_ID); request->set_instance(RADIO_INSTANCE_ID);
    request->set_method(RADIO_VIDEO_CONTROL_METHOD_ID);
    auto bytes=vsomeip::runtime::get()->create_payload();
    bytes->set_data(mm_stream::encode(command)); request->set_payload(bytes); app->send(request);
}
void on_video_reply(const std::shared_ptr<vsomeip::message> &message) {
    const auto p=message->get_payload(); if (!p) return;
    mm_stream::Catalog catalog; mm_stream::Status status;
    if (mm_stream::decode(p->get_data(),p->get_length(),catalog)) video_inbox.receive(std::move(catalog));
    else if (mm_stream::decode(p->get_data(),p->get_length(),status)) video_inbox.receive(status);
}
void on_video_frame(const std::shared_ptr<vsomeip::message> &message) {
    const auto p=message->get_payload(); if (!p) return;
    mm_stream::Frame frame;
    if (mm_stream::decode(p->get_data(),p->get_length(),frame))
        video_inbox.receive(std::move(frame),mm_stream::Clock::now());
}

void request_radio_events() {
    app->register_message_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_SLIDE_METHOD_ID,on_slide_reply);
    app->register_message_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,
                                  RADIO_VIDEO_CONTROL_METHOD_ID,on_video_reply);
    app->register_message_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,
                                  RADIO_VIDEO_FRAME_EVENT_ID,on_video_frame);
    app->request_event(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_VIDEO_FRAME_EVENT_ID,
        std::set<vsomeip::eventgroup_t>{RADIO_VIDEO_EVENTGROUP_ID},
        vsomeip::event_type_e::ET_EVENT,vsomeip::reliability_type_e::RT_RELIABLE);
    app->subscribe(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_VIDEO_EVENTGROUP_ID);
    app->register_message_handler(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                                  RADIO_VOLUME_EVENT_ID, on_volume_message);
    app->register_message_handler(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                                  RADIO_STATION_EVENT_ID, on_station_message);
    app->register_message_handler(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                                  RADIO_SONG_EVENT_ID, on_song_message);
    app->register_message_handler(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                                  RADIO_ARTIST_EVENT_ID, on_artist_message);

    const std::set<vsomeip::eventgroup_t> groups{RADIO_EVENTGROUP_ID};
    for (vsomeip::event_t id : {RADIO_VOLUME_EVENT_ID, RADIO_STATION_EVENT_ID,
                                RADIO_SONG_EVENT_ID, RADIO_ARTIST_EVENT_ID}) {
        app->request_event(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, id, groups,
                           vsomeip::event_type_e::ET_FIELD);
    }
    app->subscribe(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_EVENTGROUP_ID);

    app->register_message_handler(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                                  RADIO_HEALTH_EVENT_ID, on_radio_health_event);
    const std::set<vsomeip::eventgroup_t> health_group{RADIO_HEALTH_EVENTGROUP_ID};
    app->request_event(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                       RADIO_HEALTH_EVENT_ID, health_group,
                       vsomeip::event_type_e::ET_FIELD);
    app->subscribe(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_HEALTH_EVENTGROUP_ID);
}

void request_engine_events() {
    app->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                                  ENGINE_MOTION_EVENT_ID, on_engine_motion_event);
    app->register_message_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                                  ENGINE_HEALTH_EVENT_ID, on_engine_health_event);
    app->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID,
                       std::set<vsomeip::eventgroup_t>{ENGINE_MOTION_EVENTGROUP_ID},
                       vsomeip::event_type_e::ET_FIELD);
    app->request_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_HEALTH_EVENT_ID,
                       std::set<vsomeip::eventgroup_t>{ENGINE_HEALTH_EVENTGROUP_ID},
                       vsomeip::event_type_e::ET_FIELD);
    app->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
    app->subscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_HEALTH_EVENTGROUP_ID);
}

void request_sensor_events() {
    app->register_message_handler(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID,
                                  SENSORS_CAMERA_STATUS_EVENT_ID, on_sensor_status);
    app->register_message_handler(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID,
                                  SENSORS_CAMERA_FRAME_EVENT_ID, on_sensor_frame);
    app->register_message_handler(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID,
                                  SENSORS_ULTRASONIC_EVENT_ID, on_sensor_ultrasonic);
    app->register_message_handler(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID,
                                  SENSORS_HEALTH_EVENT_ID, on_sensor_health_event);
    for (const auto &binding : {
            std::make_pair(SENSORS_HEALTH_EVENT_ID, SENSORS_HEALTH_EVENTGROUP_ID),
            std::make_pair(SENSORS_CAMERA_STATUS_EVENT_ID, SENSORS_CAMERA_STATUS_EVENTGROUP_ID),
            std::make_pair(SENSORS_CAMERA_FRAME_EVENT_ID, SENSORS_CAMERA_EVENTGROUP_ID),
            std::make_pair(SENSORS_ULTRASONIC_EVENT_ID, SENSORS_ULTRASONIC_EVENTGROUP_ID)}) {
        app->request_event(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID,
                           static_cast<vsomeip::event_t>(binding.first),
                           std::set<vsomeip::eventgroup_t>{
                               static_cast<vsomeip::eventgroup_t>(binding.second)},
                           vsomeip::event_type_e::ET_FIELD,
                           vsomeip::reliability_type_e::RT_RELIABLE);
        app->subscribe(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID, binding.second);
    }
}

bool setup_vsomeip() {
    app = vsomeip::runtime::get()->create_application("Multimedia client");
    if (!app || !vsomeip_identity::init(app, MULTIMEDIA_CLIENT_ID))
        return false;
    app->register_availability_handler(RADIO_SERVICE_ID, RADIO_INSTANCE_ID,
                                       on_radio_availability);
    app->register_availability_handler(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID,
                                       on_engine_availability);
    request_radio_events();
    request_engine_events();
    app->register_availability_handler(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID,
                                       on_sensor_availability);
    request_sensor_events();
    request_controller_events();
    app->request_service(RADIO_SERVICE_ID, RADIO_INSTANCE_ID);
    app->request_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
    app->request_service(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID);
    return true;
}

enum ColorPair {
    PairNormal = 0,
    PairGood = 1,
    PairWarning = 2,
    PairError = 3,
    PairMagenta = 4,
    PairMuted = 5,
    PairHeading = 6,
    PairControllerTuning = 7,
    PairVideoFirst = 8
};

int palette_color(TextColor color) {
    switch (color) {
    case TextColor::Red: return PairError;
    case TextColor::Yellow: return PairWarning;
    case TextColor::Magenta: return PairMagenta;
    case TextColor::Default: return PairNormal;
    }
    return PairNormal;
}

class Terminal {
public:
    bool initialize(bool redirect_logs = true) {
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
            std::cerr << "multimedia-client requires an interactive terminal (TTY)\n";
            return false;
        }
        std::setlocale(LC_ALL, "");
        if (MB_CUR_MAX == 1)
            std::setlocale(LC_CTYPE, "C.UTF-8");
        if (!std::getenv("TERM"))
            setenv("TERM", "xterm", 0);

        // Use a dedicated copy of stdout for ncurses. Library messages can
        // subsequently go to a log file without corrupting the display.
        const int screen_fd = dup(STDOUT_FILENO);
        if (screen_fd < 0)
            return false;
        screen_output_ = fdopen(screen_fd, "w");
        if (!screen_output_) {
            close(screen_fd);
            return false;
        }
        setvbuf(screen_output_, nullptr, _IONBF, 0);
        screen_ = newterm(nullptr, screen_output_, stdin);
        if (!screen_)
            return false;
        set_term(screen_);
        cbreak();
        noecho();
        keypad(stdscr, TRUE);
        mm_client_load::register_keys();
        wtimeout(stdscr, kRefreshMs);
        curs_set(0);
        set_escdelay(25);
        if (has_colors()) {
            start_color();
            default_colors_ = use_default_colors() == OK;
            const short background = default_colors_ ? -1 : COLOR_BLACK;
            init_pair(PairGood, COLOR_GREEN, background);
            init_pair(PairWarning, COLOR_YELLOW, background);
            init_pair(PairError, COLOR_RED, background);
            init_pair(PairMagenta, COLOR_MAGENTA, background);
            init_pair(PairMuted, COLOR_CYAN, background);
            init_pair(PairHeading, COLOR_WHITE, background);
            // Dedicated, non-video pair. xterm-compatible palettes expose
            // bright yellow as index 11; use standard yellow on 8-colour terminals.
            if (init_pair(PairControllerTuning, COLORS >= 16 ? 11 : COLOR_YELLOW, background) == ERR)
                init_pair(PairControllerTuning, COLOR_YELLOW, COLOR_BLACK);
            colors_ = true;
        }
        if (redirect_logs) redirect_console_logs();
        return true;
    }

    ~Terminal() {
        if (video_window_)
            delwin(video_window_);
        if (screen_) {
            set_term(screen_);
            endwin();
            delscreen(screen_);
        }
        if (screen_output_)
            fclose(screen_output_);
        if (saved_stdout_ >= 0) {
            fflush(stdout);
            dup2(saved_stdout_, STDOUT_FILENO);
            close(saved_stdout_);
        }
        if (saved_stderr_ >= 0) {
            fflush(stderr);
            dup2(saved_stderr_, STDERR_FILENO);
            close(saved_stderr_);
        }
    }

    int read_key(wint_t &key) const {
        return get_wch(&key);
    }

    bool set_controller_indicator(controller_auth::Indicator indicator) {
        const bool changed=controller_indicator_!=indicator;
        controller_indicator_=indicator; return changed;
    }

    bool set_demo_status(const std::string &drive_label,const std::string &runner_label,
                         const std::string &drive_warning) {
        const bool changed=drive_label_!=drive_label||runner_label_!=runner_label||drive_warning_!=drive_warning;
        drive_label_=drive_label;runner_label_=runner_label;drive_warning_=drive_warning;return changed;
    }
    bool set_presentation_notice(const std::string &value) {
        const bool changed=presentation_notice_!=value; presentation_notice_=value; return changed;
    }
    bool set_parking_state(parking::State value) {
        const bool changed=parking_state_!=value; parking_state_=value; return changed;
    }
    bool set_client_load(const mm_client_load::Snapshot &load, int actual_cpu) {
        const auto old = client_load_;
        const bool changed = old.cpu_percent != load.cpu_percent ||
            old.ram_rate_mibs != load.ram_rate_mibs || old.ram_bytes != load.ram_bytes ||
            old.cpu_error != load.cpu_error || old.ram_error != load.ram_error;
        const bool cpu_changed = actual_cpu_ != actual_cpu && (load.active() || old.active());
        client_load_ = load; actual_cpu_ = actual_cpu;
        return changed || cpu_changed;
    }
    void set_input_timeout(int milliseconds) const {
        wtimeout(stdscr, milliseconds);
    }

    void render(const ClientState &s, bool monitor,
                const sensors::ClientView &sensor_view,
                const controller::Snapshot &ctrl, bool ctrl_fresh) const {
        erase();
        int rows, cols;
        getmaxyx(stdscr, rows, cols);
        if (rows < 6 || cols < 28) {
            draw_text(0, 0, cols - 1, "Resize terminal (min 28x6)", PairWarning, true);
            refresh();
            return;
        }
        const int content_width = cols - 2;
        if (s.radio.availability == Availability::Unavailable) {
            draw_text(0, 1, content_width, "RADIO UNAVAILABLE", PairError, true);
            draw_text(1, 1, content_width, "Waiting for radio service", PairMuted);
            draw_text(2, 1, content_width, "Last title: " + s.last_good_title, PairMuted);
        } else if (s.radio.availability == Availability::Unknown) {
            draw_text(0, 1, content_width, "RADIO", PairHeading, true);
            draw_text(1, 1, content_width, "Connecting to radio service...", PairMuted);
        } else if (s.title_received && s.title == "-off-" && !s.ram_warning) {
            draw_text(0, 1, content_width, "RADIO OFF", PairHeading, true);
            draw_text(1, 1, content_width, "ESC  Switch radio on", PairMuted);
        } else if (s.ram_warning) {
            draw_text(0, 1, content_width, "RADIO / MEMORY WARNING", PairError, true);
            draw_text(1, 1, content_width, "!  R A M  !", PairError, true, true);
            draw_text(2, 1, content_width, "Memory allocation failed", PairError);
        } else {
            draw_text(0, 1, content_width,
                      s.station_received ? s.station : "Radio station: --", PairHeading, true);
            draw_text(1, 1, content_width,
                      s.title_received ? s.title : "Waiting for song...", PairNormal, true);
            draw_text(2, 1, content_width,
                      s.artist_received ? s.artist : "", PairMuted);
        }
        draw_volume(3, cols, s);
        draw_status(4, cols, s);
        draw_text(5, 1, content_width,
                  "? Help | +/- Vol  SPC Station  ESC Power  M Mon  V Video  Q Quit", PairMuted);
        if (rows > 6 && (monitor || client_load_.active()))
            draw_text(6, 1, content_width, client_load_text(), client_load_.active() ? PairWarning : PairMuted, true);
        if (monitor)
            draw_monitor(s, sensor_view, ctrl, ctrl_fresh, rows, cols);
        else if (rows>7 && !presentation_notice_.empty())
            draw_text(7,1,content_width,presentation_notice_,PairHeading,true);
        refresh();
    }

    void render_help() const {
        erase();
        int rows, cols;
        getmaxyx(stdscr, rows, cols);
        const std::vector<std::string> lines={
            "AUTO APPS / KEYBOARD HELP  (? or ESC to close)",
            "RADIO   +/- Volume | SPACE Station | ESC Power",
            "        M Monitor | V Video | X Close video | Q Quit",
            "DRIVE   RIGHT Faster | LEFT Slower / Halt / Reverse",
            "        C Start automatic cycle (from PARK)",
            "        s Normal stop (auto: park at next Halt; manual: Halt, then Park)",
            "        S (Shift+s) or sss within 750 ms: emergency PARK + reset counters",
            runner_label_.empty()?"DEMO    Start with radio --demo FILE to enable the runner":
                                  "DEMO    D Start (guided: Pause/Resume) | A Abort and Park",
            "SYSTEM  O Open/Close Controller | I Next diagnostics",
            "        T Unlock tuning | Up/Down Select | PgUp/PgDn Page | +/- Edit | Enter Apply",
            "        U Auto load | W Save | L Load | R Reset monitor counters",
            "        PIN/profile name: shortcuts disabled; ESC cancels.",
            "        Other profile dialogs: S / sss or A cancel and Park.",
            "FAULT   Shift+Up/Down: client CPU +/-25% of one CPU",
            "        Ctrl+Up/Down: client RAM rate +/-16 MiB/s (0 = hold, negative = free)",
            "        RAM grows until OOM; Q releases client load on normal exit.",
            "VIDEO   UP/DOWN Select | ENTER Play | R Refresh | X Back",
            "        Wait for confirmed mode before pressing the next arrow.",
            "? or ESC: return to previous view"
        };
        for (std::size_t i=0;i<lines.size() && static_cast<int>(i)<rows;++i)
            draw_text(static_cast<int>(i),1,cols-2,lines[i],i==0?PairHeading:PairMuted,i==0);
        refresh();
    }

    // Video and camera share a single full-screen ncurses window and the
    // same libcaca-canvas renderer. Neither SOME/IP callback touches curses.
    bool begin_fullscreen(int &rows, int &cols) {
        getmaxyx(stdscr, rows, cols);
        if (rows <= 0 || cols <= 0)
            return false;
        if (!video_window_ || rows != video_rows_ || cols != video_cols_) {
            if (video_window_)
                delwin(video_window_);
            video_window_ = newwin(rows, cols, 0, 0);
            video_rows_ = rows;
            video_cols_ = cols;
        }
        if (!video_window_)
            return false;
        werase(video_window_);
        return true;
    }

    void render_video(const mm_stream::Player &player, const ClientState &s) {
        int rows = 0, cols = 0;
        if (!begin_fullscreen(rows, cols))
            return;
        if (cols < mm_stream::kMinimumColumns ||
            rows < mm_stream::kMinimumRows + 1) {
            video_line(1, "VIDEO  (X/V to return)", PairHeading, true);
            video_line(2, "Resize terminal to at least 100x31 characters", PairWarning);
        } else if (player.playing()) {
            draw_video_frame(player, rows, cols);
        } else {
            draw_video_library(player, rows, cols);
        }
        draw_status(0, cols, s, video_window_);
        wnoutrefresh(video_window_);
        doupdate();
    }

    bool render_static_frame(const mm_stream::Frame *frame,const std::string &name,const ClientState &s) {
        int rows=0,cols=0;if(!begin_fullscreen(rows,cols))return false;
        bool rendered=false;
        if(!frame) {video_line(1,"SLIDE: "+name,PairHeading,true);video_line(3,"Requesting frame from Multimedia service...",PairWarning);}
        else if(cols<frame->max_width || rows<frame->max_height+2){
            video_line(1,"SLIDE: "+name,PairHeading,true);
            video_line(3,"Resize terminal to at least "+std::to_string(frame->max_width)+"x"+std::to_string(frame->max_height+2),PairWarning);
        }else{draw_character_frame(*frame,rows,cols,1,1);rendered=true;}
        if(rows>1)video_line(rows-1,presentation_notice_,PairHeading);
        draw_status(0,cols,s,video_window_);wnoutrefresh(video_window_);doupdate();return rendered;
    }

    // Static, symmetric and exclusively English safety notice.
    void render_fast_warning(const ClientState &s, bool monitor) {
        int rows = 0, cols = 0;
        if (!begin_fullscreen(rows, cols)) return;
        const auto lines = fast_warning::artwork();
        const int width = static_cast<int>(lines.front().size());
        const int left = std::max(0, (cols - width) / 2);
        const int top = std::max(1, (rows - static_cast<int>(lines.size())) / 2);
        for (std::size_t i = 0; i < lines.size() && top + static_cast<int>(i) < rows; ++i) {
            const int color = i == 1 || i == 7 ? PairError :
                              i == 8 || i == 9 ? PairWarning : PairHeading;
            video_line(top + static_cast<int>(i), lines[i], color,
                       i == 1 || i == 7 || i == 8, false, left);
        }
        (void)monitor;
        draw_status(0, cols, s, video_window_);
        wnoutrefresh(video_window_);
        doupdate();
    }

    void render_camera(const sensors::ClientView &view,
                       std::chrono::steady_clock::time_point now,
                       const ClientState &s, bool monitor) {
        int rows = 0, cols = 0;
        if (!begin_fullscreen(rows, cols))
            return;
        const sensors::CameraFrame *frame = view.fresh_frame(now);
        if (cols < sensors::kMinCameraWidth || rows < sensors::kMinCameraHeight + 2) {
            video_line(1, "REAR CAMERA / PARKING ASSIST", PairWarning, true);
            video_line(3, "Resize terminal to at least 100x32 characters", PairWarning);
        } else if (!frame) {
            video_line(1, "REAR CAMERA / PARKING ASSIST", PairHeading, true);
            if (!view.online())
                video_line(3, "SENSORS SERVICE UNAVAILABLE", PairError, true);
            else if (view.camera_state(now) == sensors::CameraState::Fault)
                video_line(3, "CAMERA UNAVAILABLE: ENGINE MOTION UNKNOWN", PairError, true);
            else if (view.camera_state(now) == sensors::CameraState::Inactive)
                video_line(3, "CAMERA STARTING / AWAITING MOTION", PairWarning);
            else if (view.camera_state(now) == sensors::CameraState::Unknown)
                video_line(3, "CAMERA STATUS UNAVAILABLE OR STALE", PairError, true);
            else
                video_line(3, "NO FRESH CAMERA FRAMES", PairError, true);
            video_line(5, "Old camera frames are never displayed as live video.", PairMuted);
        } else if (cols < frame->width || rows < frame->height + 2) {
            video_line(1, "REAR CAMERA / PARKING ASSIST", PairHeading, true);
            video_line(3, "Camera requires a terminal of at least " +
                       std::to_string(frame->width) + "x" +
                       std::to_string(frame->height + 2), PairWarning);
        } else {
            const int offset_x=(cols-frame->width)/2;
            const int offset_y=1+(rows-2-frame->height)/2;
            for (int y=0;y<frame->height;++y) for (int x=0;x<frame->width;++x) {
                const auto &cell=frame->at(x,y);
                wattrset(video_window_,video_attribute(cell.colors&15,(cell.colors>>4)&15));
                mvwaddch(video_window_,offset_y+y,offset_x+x,static_cast<unsigned char>(cell.glyph));
            }
            wattrset(video_window_,A_NORMAL);
            {
                const auto *ranges = view.fresh_ultrasonic(now);
                if (ranges && ranges->valid_mask) {
                    int minimum = 65536;
                    auto distance = [&](int index) {
                        if ((ranges->valid_mask & (1u << index)) == 0)
                            return std::string("--");
                        minimum = std::min(minimum, static_cast<int>(ranges->millimeters[index]));
                        return std::to_string(ranges->millimeters[index]);
                    };
                    // Call in sensor order; an invalid reading is not a zero-distance alarm.
                    const std::string left = distance(0);
                    const std::string mid_left = distance(1);
                    const std::string mid_right = distance(2);
                    const std::string right = distance(3);
                    const int color = minimum <= parking::kStopMm ? PairError :
                                      minimum < 3000 ? PairWarning : PairGood;
                    const int label_row = rows - 1;
                    video_line(label_row, "REAR ULTRASONIC [mm]  L:" + left +
                               " ML:" + mid_left + " MR:" + mid_right + " R:" + right +
                               (parking_state_==parking::State::Blocked?"  REVERSE BLOCKED":""),
                               color, true);
                } else {
                    video_line(rows - 1, "ULTRASONIC DATA UNAVAILABLE / STALE", PairWarning);
                }
            }
        }
        (void)monitor;
        draw_status(0, cols, s, video_window_);
        wnoutrefresh(video_window_);
        doupdate();
    }

private:
    static std::string printable(const std::string &text) {
        std::string result = text;
        for (char &character : result) {
            if (static_cast<unsigned char>(character) < 32 || character == 127)
                character = '?';
        }
        return result;
    }

    void video_line(int row, const std::string &text, int color = PairNormal,
                    bool bold = false, bool reverse = false, int column = 1) const {
        if (!video_window_ || row < 0 || row >= video_rows_ ||
            column < 0 || column >= video_cols_)
            return;
        int attrs = attribute(color, bold, reverse);
        wattrset(video_window_, attrs);
        const std::string clean = printable(text);
        mvwaddnstr(video_window_, row, column, clean.c_str(), video_cols_ - column);
        wattrset(video_window_, A_NORMAL);
    }

    void draw_video_library(const mm_stream::Player &player, int rows, int cols) const {
        video_line(1, "VIDEO LIBRARY", PairHeading, true);
        video_line(2, "Multimedia service / remote library", PairMuted);
        video_line(4, "Select an animation (X stops playback):", PairNormal);
        const auto &entries = player.entries();
        const int slots = std::max(0, rows - 9);
        const std::size_t visible = static_cast<std::size_t>(slots);
        const std::size_t first = player.selection() >= visible && visible > 0
                ? player.selection() - visible + 1 : 0;
        for (std::size_t index = first;
             index < entries.size() && index - first < visible; ++index) {
            const bool chosen = index == player.selection();
            std::string name = entries[index].name;
            if (entries[index].directory)
                name += "  [frames/]";
            video_line(static_cast<int>(index - first) + 6,
                       (chosen ? "> " : "  ") + name,
                       chosen ? PairHeading : PairNormal, chosen, chosen, 2);
        }
        if (entries.empty() && player.message().empty())
            video_line(6, "No animations found", PairWarning);
        if (!player.message().empty())
            video_line(rows - 3, player.message(), PairWarning);
        video_line(rows - 1,
                   "UP/DOWN Select   ENTER Play   R Reload   V/ESC/X Radio   Q Quit",
                   PairMuted);
        (void)cols;
    }

    // libcaca uses the 16 DOS ANSI colour IDs (BGR), whereas curses uses
    // the conventional RGB numbering. Allocate pairs lazily for the media.
    int video_color(unsigned c, bool foreground) const {
        static const short caca_to_curses[] = {
            COLOR_BLACK, COLOR_BLUE, COLOR_GREEN, COLOR_CYAN,
            COLOR_RED, COLOR_MAGENTA, COLOR_YELLOW, COLOR_WHITE
        };
        if (c >= 16)
            return default_colors_ ? -1 : (foreground ? COLOR_WHITE : COLOR_BLACK);
        int mapped = caca_to_curses[c % 8];
        if (c >= 8 && COLORS >= 16)
            mapped += 8;
        return mapped;
    }

    int video_attribute(unsigned fg, unsigned bg) {
        if (!colors_)
            return 0;
        const int foreground = video_color(fg, true);
        const int background = video_color(bg, false);
        const auto key = std::make_pair(foreground, background);
        auto found = video_pairs_.find(key);
        short pair = 0;
        if (found != video_pairs_.end()) {
            pair = found->second;
        } else if (next_video_pair_ < COLOR_PAIRS && next_video_pair_ < SHRT_MAX) {
            const short candidate = static_cast<short>(next_video_pair_);
            if (init_pair(candidate, static_cast<short>(foreground),
                          static_cast<short>(background)) == OK) {
                pair = candidate;
                video_pairs_.emplace(key, pair);
                ++next_video_pair_;
            }
        }
        return COLOR_PAIR(pair) | (fg >= 8 && fg < 16 && COLORS < 16 ? A_BOLD : 0);
    }

    void draw_video_frame(const mm_stream::Player &player, int rows, int cols) {
        const auto *frame=player.frame();
        if (!frame) {
            video_line(1,"VIDEO: "+player.selected_name(),PairHeading,true);
            video_line(3,player.message(),PairWarning,true);
            video_line(5,"X: return to video library",PairMuted);
            return;
        }
        const int need_cols=std::max(mm_stream::kMinimumColumns,int(frame->max_width));
        const int need_rows=1+std::max(mm_stream::kMinimumRows,int(frame->max_height));
        if (cols<need_cols || rows<need_rows) {
            video_line(1,"VIDEO: "+player.selected_name(),PairHeading,true);
            video_line(3,"This animation requires a terminal of at least "+
                       std::to_string(need_cols)+"x"+std::to_string(need_rows),PairWarning);
            video_line(5,"Resize the terminal, or press X to select another video.");
            return;
        }
        draw_character_frame(*frame,rows,cols,1,0);
    }
    void draw_character_frame(const mm_stream::Frame &value,int rows,int cols,int top,int bottom) {
        const auto *frame=&value;
        const int offset_x=(cols-frame->max_width)/2;
        const int offset_y=top+(rows-top-bottom-frame->max_height)/2;
        int last_attr=-1;
        for (int y=0;y<frame->height;++y) for (int x=0;x<frame->width;++x) {
            const auto &cell=frame->cells[std::size_t(y)*frame->width+x];
            if (!cell.glyph) continue; // fullwidth continuation
            const wchar_t wc=static_cast<wchar_t>(cell.glyph);
            const int width=wcwidth(wc);
            if (width<=0 || x+width>frame->width || offset_x+x+width>cols) continue;
            const int attr=video_attribute(cell.fg,cell.bg);
            if (attr!=last_attr) {wattrset(video_window_,attr);last_attr=attr;}
            const wchar_t text[2]={wc,0};
            mvwaddnwstr(video_window_,offset_y+y,offset_x+x,text,1);
        }
        wattrset(video_window_,A_NORMAL);
    }

    void redirect_console_logs() {
        const char *path = "/tmp/multimedia-client-vsomeip.log";
        const int log_fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (log_fd < 0)
            return;
        saved_stdout_ = dup(STDOUT_FILENO);
        saved_stderr_ = dup(STDERR_FILENO);
        fflush(stdout);
        fflush(stderr);
        dup2(log_fd, STDOUT_FILENO);
        dup2(log_fd, STDERR_FILENO);
        close(log_fd);
    }

    int attribute(int pair, bool bold = false, bool reverse = false) const {
        int attr = 0;
        if (colors_ && pair)
            attr |= COLOR_PAIR(pair);
        if (bold || (pair == PairError && !colors_))
            attr |= A_BOLD;
        if (reverse)
            attr |= A_REVERSE;
        return attr;
    }

    void draw_text(int row, int col, int width, const std::string &text,
                   int pair = PairNormal, bool bold = false, bool reverse = false) const {
        if (width <= 0)
            return;
        draw_styled(row, col, width, mm_ui::parse_styled_text(text),
                    pair, bold, reverse);
    }

    void draw_styled(int row, int col, int width, const StyledText &styled,
                     int base_pair, bool bold, bool reverse) const {
        int screen_rows, screen_cols;
        getmaxyx(stdscr, screen_rows, screen_cols);
        if (row < 0 || row >= screen_rows || col >= screen_cols - 1)
            return;
        const int limit = std::min(screen_cols - 1, col + width);
        int x = col;
        for (const auto &glyph : styled.glyphs) {
            const int char_width = wcwidth(glyph.value);
            if (char_width <= 0)
                continue;
            if (x + char_width > limit)
                break;
            const int color = glyph.color == TextColor::Default
                    ? base_pair : palette_color(glyph.color);
            const int attr = attribute(color, bold || glyph.color != TextColor::Default, reverse);
            wchar_t character[2] = {glyph.value, L'\0'};
            wattrset(stdscr, attr);
            mvaddnwstr(row, x, character, 1);
            wattrset(stdscr, A_NORMAL);
            x += char_width;
        }
    }

    void draw_volume(int row, int cols, const ClientState &s) const {
        const std::string label = "VOL ";
        draw_text(row, 1, cols - 2, label, PairMuted);
        if (!s.volume_received || s.radio.availability != Availability::Available) {
            draw_text(row, 5, cols - 6, "--", PairMuted);
            return;
        }
        const unsigned volume = std::min(100u, s.volume);
        const int bar_size = std::min(20, std::max(0, cols - 17));
        if (bar_size < 4) {
            draw_text(row, 5, cols - 6, std::to_string(volume) + "%");
            return;
        }
        const int filled = static_cast<int>((volume * bar_size + 50) / 100);
        const std::string meter = "[" + std::string(filled, '#') +
                                  std::string(bar_size - filled, '-') + "] ";
        draw_text(row, 5, cols - 6, meter + std::to_string(volume) + "%",
                  PairNormal);
    }

    std::string client_load_text(bool compact = false) const {
        const auto &load = client_load_;
        const auto ram_mib = load.ram_bytes / (1024u * 1024u);
        const auto rate = (load.ram_rate_mibs > 0 ? "+" : "") + std::to_string(load.ram_rate_mibs);
        const auto actual = actual_cpu_ < 0 ? "--" : std::to_string(actual_cpu_) + "%";
        if (compact)
            return "CL:" + std::to_string(load.cpu_percent) + "% " +
                std::to_string(ram_mib) + "M " + rate + "M/s" +
                (load.cpu_error ? " CPU ERR" : "") + (load.ram_error ? " RAM ERR" : "");
        return "CLIENT CPU " + std::to_string(load.cpu_percent) + "% req / " + actual +
            " actual | RAM " + std::to_string(ram_mib) + " MiB " + rate + " MiB/s" +
            (load.cpu_error ? " CPU ERR" : "") + (load.ram_error ? " RAM ERR" : "");
    }

    void draw_status(int row, int cols, const ClientState &s, WINDOW *window = nullptr) const {
        int x = 1;
        const int limit = cols - 1;
        const bool narrow = cols < 44;
        struct StatusToken { std::string value; int pair; bool bold; };
        std::vector<StatusToken> tokens;
        auto token = [&](const std::string &value, int pair, bool bold = false) {
            tokens.push_back({value,pair,bold});
            x += static_cast<int>(value.size());
        };
        auto sep = [&]() { token(narrow ? " " : " | ", PairMuted); };
        const char *cpu_label = narrow ? "C!" : " CPU!";
        const char *ram_label = narrow ? "M!" : " RAM!";

        if (s.engine.availability != Availability::Available ||
            s.direction == Direction::Unknown) {
            if (s.last_known_direction != Direction::Unknown)
                token(std::string("~ ") + direction_text(s.last_known_direction),
                      PairWarning, true);
            else
                token("? DIR", PairWarning, true);
        } else if (s.mode_stale) {
            token(std::string("~ ") + direction_text(s.direction), PairWarning, true);
        } else if (s.motion.emergency && !s.motion.stopped) {
            token("BRAKE", PairError, true);
        } else if (s.direction == Direction::Reverse) {
            token("< REV", PairWarning, true);
        } else if (s.direction == Direction::Fast) {
            token("! FAST", PairError, true);
        } else if (s.direction == Direction::Parking) {
            token("PARK", PairMuted, true);
        } else {
            token(s.direction == Direction::Halt ? "HALT" : "> SLOW",
                  s.direction == Direction::Halt ? PairWarning : PairGood, true);
        }
        const bool speed_fresh=s.motion_fresh(std::chrono::steady_clock::now());
        token(speed_fresh ? " " + s.motion.display_kmh() + " km/h" : " -- km/h",
              speed_fresh ? PairNormal : PairWarning, true);
        sep();
        const auto input_index=tokens.size();
        token(drive_label_, PairMuted, true);
        // Separate client injection from the Radio SERVICE health. Letters
        // are also readable on terminals without color, including RAM hold.
        if (client_load_.active()) {
            const bool cpu=client_load_.cpu_percent || client_load_.cpu_error;
            const bool ram=client_load_.ram_bytes || client_load_.ram_rate_mibs || client_load_.ram_error;
            sep(); token(std::string("CL:")+(cpu?"C":"")+(ram?"M":"")+
                         (client_load_.cpu_error||client_load_.ram_error?"!":""),
                         ram||client_load_.cpu_error?PairError:PairWarning,true);
        }
        if (parking_state_!=parking::State::Inactive) {
            sep(); token(parking::label(parking_state_),
                parking_state_==parking::State::Blocked||parking_state_==parking::State::Fault?PairError:
                parking_state_==parking::State::Limiting?PairWarning:PairGood,true);
        }
        if (!drive_warning_.empty()) { sep(); token(drive_warning_,PairWarning,true); }

        using Indicator=controller_auth::Indicator;
        if (controller_indicator_ != Indicator::Hidden) {
            sep(); token(controller_indicator_ == Indicator::Unsaved ? "O*" : "O",
                         controller_indicator_ == Indicator::Unsaved ? PairError :
                         controller_indicator_ == Indicator::Tuning ? PairControllerTuning : PairGood, true);
        }
        sep();
        draw_service_status(token, "E", s.engine);
        if (s.engine.cpu.state == Health::Degraded || s.engine.cpu.state == Health::Failed)
            token(cpu_label, PairWarning, true);
        if (s.engine.ram.state == Health::Degraded || s.engine.ram.state == Health::Failed)
            token(ram_label, PairError, true);
        sep();
        draw_service_status(token, "SNS", s.sensors);
        sep();
        draw_service_status(token, "R", s.radio);
        if (s.radio.cpu.state == Health::Degraded || s.radio.cpu.state == Health::Failed)
            token(cpu_label, PairWarning, true);
        if (s.radio.ram.state == Health::Degraded || s.radio.ram.state == Health::Failed)
            token(ram_label, PairError, true);
        if (!runner_label_.empty()) { sep(); token(runner_label_,PairWarning,true); }
        if (client_load_.active() && window && limit-x>static_cast<int>(client_load_text(true).size()+3)) {
            sep(); token(client_load_text(true),PairWarning,true);
        }
        if (x>limit) {
            auto &input=tokens[input_index].value;
            const auto width=std::max(4,static_cast<int>(input.size())-(x-limit));
            input=mm_input::fit(input,static_cast<std::size_t>(width));
        }
        x=1;
        for (const auto &part:tokens) {
            if (x>=limit) break;
            if (window) video_line(row, part.value, part.pair, part.bold, false, x);
            else draw_text(row, x, limit-x, part.value, part.pair, part.bold);
            x+=static_cast<int>(part.value.size());
        }
    }

    template <typename Add>
    static void draw_service_status(Add add, const char *name, const ServiceStatus &service) {
        std::string label(name);
        if (service.availability == Availability::Available &&
            service.communication == Communication::Stale)
            add(label + ":STALE", PairWarning, true);
        else if (service.availability == Availability::Available)
            add(label + ":+", PairGood, true);
        else if (service.availability == Availability::Unavailable)
            add(label + ":OFF", PairError, true);
        else
            add(label + ":?", PairWarning, true);
    }

    static const char *direction_text(Direction value) {
        switch (value) {
        case Direction::Slow: return "SLOW";
        case Direction::Halt: return "HALT";
        case Direction::Reverse: return "REV";
        case Direction::Fast: return "FAST";
        case Direction::Parking: return "PARK";
        case Direction::Unknown: return "UNKNOWN";
        }
        return "UNKNOWN";
    }

    static const char *availability_text(Availability value) {
        switch (value) {
        case Availability::Available: return "AVAILABLE";
        case Availability::Unavailable: return "UNAVAILABLE";
        case Availability::Unknown: return "UNKNOWN";
        }
        return "UNKNOWN";
    }

    static const char *communication_text(Communication value) {
        switch (value) {
        case Communication::Unknown: return "UNKNOWN";
        case Communication::Receiving: return "EVENTS SEEN";
        case Communication::Unavailable: return "UNAVAILABLE";
        case Communication::Stale: return "STALE";
        }
        return "UNKNOWN";
    }

    static std::string health_text(const mm_ui::HealthAxis &axis) {
        const char *status = "UNKNOWN";
        switch (axis.state) {
        case Health::Normal: status = "NORMAL"; break;
        case Health::Degraded: status = "DEGRADED"; break;
        case Health::Failed: status = "FAILED"; break;
        case Health::Unknown: break;
        }
        if (axis.source == Evidence::DemoIndicator)
            return std::string(status) + " (demo)";
        return status;
    }

    static std::string age_text(const ServiceStatus &service) {
        if (!service.has_message)
            return "--";
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - service.last_message).count();
        std::ostringstream out;
        out << std::fixed << std::setprecision(1)
            << std::max<std::int64_t>(0, age) / 1000.0 << "s ago";
        return out.str();
    }

    static std::string health_age_text(bool seen,
                    std::chrono::steady_clock::time_point time) {
        if (!seen)
            return "--";
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - time).count();
        std::ostringstream out;
        out << std::fixed << std::setprecision(1)
            << std::max<std::int64_t>(0, age) / 1000.0 << "s ago";
        return out.str();
    }

    static std::string cpu_text(const ServiceStatus &service, bool share) {
        if (!service.cpu_metrics.available)
            return "--";
        std::ostringstream out;
        out << std::fixed << std::setprecision(1);
        if (share)
            out << service.cpu_metrics.cpu_share_percent << "%";
        else
            out << service.cpu_metrics.deadline_overrun_ms << "ms";
        return out.str();
    }

    static std::string overrun_text(const ServiceStatus &service) {
        return service.availability==Availability::Available && service.cpu_metrics.available &&
               service.overruns.seen ? std::to_string(service.overruns.value()) : "--";
    }

    static std::string ram_text(const ServiceStatus &service) {
        if (!service.ram_metrics.available)
            return "--";
        std::ostringstream out;
        out << std::fixed << std::setprecision(0);
        if (service.ram_metrics.allocated_bytes < 1024 * 1024)
            out << service.ram_metrics.allocated_bytes / 1024.0 << " KiB";
        else
            out << service.ram_metrics.allocated_bytes / (1024.0 * 1024.0) << " MiB";
        return out.str();
    }

    void draw_monitor(const ClientState &s, const sensors::ClientView &view,
                      const controller::Snapshot &ctrl, bool ctrl_fresh,
                      int rows, int cols) const {
        if (rows < kMonitorMinRows || cols < kMonitorMinCols) {
            draw_text(7, 1, cols - 2, "Monitor: resize to at least 87x17", PairWarning);
            return;
        }
        draw_text(7, 1, cols - 2,
                  "INTERFERENCE MONITOR (M close)  " + drive_label_,
                  PairHeading, true);
        // Use the same visual order as the Controller. QM describes the
        // resource partition, not a fourth synthetic application worker.
        constexpr int label_x=controller_ui::kTableLabelX, label_width=controller_ui::kTableLabelWidth,
                      value_width=controller_ui::kTableValueWidth;
        const auto &qm=ctrl.nodes[static_cast<unsigned>(controller::Target::Qm)];
        const bool qm_fresh=ctrl_fresh && qm.age_ms!=0xffffffffu;
        for (unsigned col=0;col<4;++col)
            draw_text(8,controller_ui::display_x(col),value_width,controller::target_name(controller_ui::display_targets()[col]),PairHeading,true);
        auto line = [&](int row, const std::string &name,
                        const std::string &radio_value, const std::string &engine_value,
                        const std::string &sensor_value, const std::string &qm_value="N/A") {
            if (row >= rows) return;
            draw_text(row,label_x,label_width,name,PairMuted);
            for(unsigned col=0;col<4;++col) {
                using T=controller::Target;
                switch(controller_ui::display_targets()[col]) {
                case T::Engine: draw_text(row,controller_ui::display_x(col),value_width,engine_value);break;
                case T::Sensors: draw_text(row,controller_ui::display_x(col),value_width,sensor_value);break;
                case T::Qm: draw_text(row,controller_ui::display_x(col),value_width,qm_value);break;
                case T::Multimedia: draw_text(row,controller_ui::display_x(col),value_width,radio_value);break;
                default: break;
                }
            }
        };
        line(9,  "Service / access", availability_text(s.radio.availability),
             availability_text(s.engine.availability), availability_text(s.sensors.availability),
             controller_ui::qm_resource_access(qm,ctrl_fresh));
        line(10, "CPU", health_text(s.radio.cpu), health_text(s.engine.cpu),
             health_text(s.sensors.cpu));
        line(11, "RAM", health_text(s.radio.ram), health_text(s.engine.ram),
             health_text(s.sensors.ram));
        line(12, "Data link", communication_text(s.radio.communication),
             communication_text(s.engine.communication), communication_text(s.sensors.communication));
        line(13, "CPU share", cpu_text(s.radio, true), cpu_text(s.engine, true),
             cpu_text(s.sensors, true));
        line(14, "Overrun", cpu_text(s.radio, false), cpu_text(s.engine, false),
             cpu_text(s.sensors, false));
        line(15, "Overrun events", overrun_text(s.radio), overrun_text(s.engine),
             overrun_text(s.sensors));
        line(16, "Allocated RAM", ram_text(s.radio), ram_text(s.engine),
             ram_text(s.sensors));
        line(17, "Last event", age_text(s.radio), age_text(s.engine), age_text(s.sensors));
        line(18, "Health / res age", health_age_text(s.radio_health_seen, s.radio_health_at),
             health_age_text(s.engine_health_seen, s.engine_health_at),
             health_age_text(s.sensors_health_seen, s.sensors_health_at),
             qm_fresh?std::to_string(qm.age_ms/1000u)+"."+std::to_string((qm.age_ms%1000u)/100u)+"s":"--");
        line(19, "Health seq", s.radio_health_seen ? std::to_string(s.radio_health_sequence) : "--",
             s.engine_health_seen ? std::to_string(s.engine_health_sequence) : "--",
             s.sensors_health_seen ? std::to_string(s.sensors_health_sequence) : "--");
        std::string direction = direction_text(s.direction);
        if (s.direction == Direction::Unknown && s.last_known_direction != Direction::Unknown)
            direction = std::string(direction_text(s.last_known_direction)) + " (last)";
        else if (s.mode_stale)
            direction += " (stale)";
        const auto now = std::chrono::steady_clock::now();
        std::string camera = "UNKNOWN";
        switch (view.camera_state(now)) {
        case sensors::CameraState::Active: camera = "ACTIVE"; break;
        case sensors::CameraState::Inactive: camera = "INACTIVE"; break;
        case sensors::CameraState::Fault: camera = "FAULT"; break;
        case sensors::CameraState::Unknown: break;
        }
        direction += s.motion_fresh(now)? " "+s.motion.display_kmh()+"km/h":" --km/h";
        line(20, "Mode / Camera", "--", direction, camera);
        std::string distances = "--";
        if (const auto *echoes = view.fresh_ultrasonic(now)) {
            std::ostringstream out;
            out << std::fixed << std::setprecision(1);
            for (unsigned i = 0; i < 4; ++i) {
                if (i) out << '/';
                if ((echoes->valid_mask & (1u << i)) != 0)
                    out << echoes->millimeters[i] / 1000.0;
                else
                    out << '-';
            }
            distances = out.str();
        }
        line(21, "Ultrasonic (m)", "--", "--", distances);
        // The resource configuration is Controller telemetry, not inferred
        // from the worker counters above. Keep the same columns as Resource Guard.
        if(rows>=28) {
            using T=controller::Target;using K=controller::Knob;
            auto resource=[&](T target,K knob){
                const auto &n=ctrl.nodes[static_cast<unsigned>(target)];
                const auto k=controller::index(knob);
                return ctrl_fresh?controller_ui::with_status(knob,n.values[k],target,n.statuses[k]):std::string("--");
            };
            for(const auto &metric:std::array<std::pair<K,const char*>,3>{{
                    {K::CpuWeight,"CPUWeight"},{K::Affinity,"Allowed CPUs"},{K::MemoryMax,"Memory max"}}}) {
                const int row=metric.first==K::CpuWeight?22:metric.first==K::Affinity?23:24;
                line(row,metric.second,resource(T::Multimedia,metric.first),resource(T::Engine,metric.first),
                     resource(T::Sensors,metric.first),resource(T::Qm,metric.first));
            }
        }
        if(rows>=24 && (rows>=28 || presentation_notice_.empty()))
            draw_text(rows>=28?26:23,1,cols-2,"QM: resource access, not worker health; N/A = not applicable; -- = unknown",PairMuted);
        if(rows>=24 && !presentation_notice_.empty()) draw_text(rows>=28?27:22,1,cols-2,presentation_notice_,PairHeading,true);
    }

public:
    void render_password(const std::string &title, const controller_auth::Secret &input,
                         const std::string &message, bool accepting = true) const {
        erase();
        int height, width;
        getmaxyx(stdscr, height, width);
        if (height < 7 || width < 30) {
            draw_text(0, 0, width - 1, "Resize terminal (min 30x7)", PairWarning);
            refresh();
            return;
        }
        draw_text(0, 2, width - 4, title, PairHeading, true);
        draw_text(1, 2, width - 4, "Input: " + drive_label_, PairMuted);
        draw_text(2, 2, width - 4, "PIN / password:", PairNormal);
        if (accepting)
            draw_text(3, 2, width - 4, std::string(input.size(), '*'));
        draw_text(4, 2, width - 4, message, PairWarning);
        if (height>8 && runner_label_.find("DEMO:PAUSE")==0)
            draw_text(7,2,width-4,presentation_notice_.empty()?runner_label_:presentation_notice_,PairMuted);
        draw_text(6, 2, width - 4, accepting ?
                  "Enter Confirm  Backspace Delete  Ctrl+U Clear  Esc Cancel" :
                  "Esc Cancel", PairMuted);
        refresh();
    }

    void render_profiles(const controller_ui::Profiles &p) const {
        erase(); int rows,cols; getmaxyx(stdscr,rows,cols);
        if(rows<7||cols<32){draw_text(0,0,cols-1,"Resize terminal (min 32x7)",PairWarning);refresh();return;}
        using Mode=controller_ui::Profiles::Mode;
        draw_text(0,2,cols-4,"TUNING PROFILES /etc/auto-apps | "+runner_label_,PairHeading,true);
        draw_text(1,2,cols-4,"Input: "+drive_label_,PairMuted);
        draw_text(2,2,cols-4,p.message(),PairMuted);
        if(p.mode()==Mode::Name){
            draw_text(3,2,cols-4,"Name: "+p.name()+"_",PairNormal,true);
            draw_text(5,2,cols-4,"Enter Save/Replace   Backspace Delete   Esc Cancel",PairWarning);
        }else if(p.mode()==Mode::Select){
            int slots=std::max(1,rows-6);
            std::size_t first=p.selected()>=static_cast<std::size_t>(slots)?p.selected()-slots+1:0;
            for(std::size_t i=first;i<p.names().size()&&i-first<static_cast<std::size_t>(slots);++i){
                bool selected=i==p.selected();
                draw_text(4+static_cast<int>(i-first),2,cols-4,(selected?"> ":"  ")+p.names()[i],selected?PairHeading:PairNormal,selected,selected);
            }
            draw_text(rows-1,2,cols-4,"UP/DOWN Select   ENTER Load   ESC Cancel",PairMuted);
        }else if(p.mode()==Mode::Applying){
            draw_text(4,2,cols-4,"Confirmed: "+p.progress(),PairWarning,true);
            draw_text(rows-1,2,cols-4,"Esc stops further changes; confirmed changes are retained.",PairMuted);
        }else draw_text(rows-1,2,cols-4,"Esc Cancel (in-flight request may complete)",PairMuted);
        refresh();
    }
    void render_controller(const controller::Snapshot &view, bool online,
                           bool fresh, bool tune_mode, std::size_t selected, bool centered,
                           bool editing, std::uint32_t proposed, int diagnostics=0,
                           const std::string &profile_message={}) const {
        erase();
        int height, width;
        getmaxyx(stdscr, height, width);
        if (width < controller_ui::kTableMinCols || height < 24) {
            draw_text(0, 1, width - 2,
                      "Controller requires a terminal of at least 87x24", PairWarning);
            refresh(); return;
        }
        draw_text(0, 2, width - 4, "SYSTEM CONTROLLER / AUTOSD 10"+ (runner_label_.empty()?std::string{}:"  |  "+runner_label_) +
                  (client_load_.active()?" | Input: "+drive_label_:std::string{}), PairHeading, true);
        const bool unsaved=controller_indicator_==controller_auth::Indicator::Unsaved;
        draw_text(1, 2, width - 4,
                  std::string(online && fresh ? "CONNECTED" : "UNAVAILABLE / STALE") +
                  "  |  QM RESOURCE GUARD  |  " +
                  (!online || !fresh || !view.tuning_enabled ? "TUNING UNAVAILABLE" :
                   tune_mode ? (unsaved ? "TUNING UNLOCKED  |  UNSAVED CHANGES" :
                                          "TUNING UNLOCKED  |  NO CHANGES") : "TUNING LOCKED"),
                  !online || !fresh ? PairError : !tune_mode ? PairGood :
                  unsaved ? PairError : PairControllerTuning, true);
        draw_text(2, 2, width - 4,
                  diagnostics ? (tune_mode ? "O Close I Next Esc Back U Auto R Reset counters ? Help" : "O Close  I Next diagnostics  Esc Back  ? Help") :
                  (tune_mode ? "O Close I Diag +/- Edit Enter Apply U Auto W Save L Load R Reset" :
                   "O Close  I Diagnostics  T Unlock tuning  Up/Down Select  ? Help"), PairMuted);
        if (client_load_.active()) draw_text(3, 2, width - 4, client_load_text(), PairWarning, true);
        else draw_text(3, 2, width - 4, "Input: "+drive_label_, PairMuted);
        constexpr int value_width=controller_ui::kTableValueWidth;
        draw_text(4, 2, 20, diagnostics ? (view.auto_enabled==1 && online && fresh ? "AUTO LOAD ON" : view.auto_enabled==0 && online && fresh ? "AUTO LOAD OFF" : "AUTO LOAD UNKNOWN") : "RESOURCE / STATUS", PairMuted);
        for (unsigned j=0; j<4; ++j)
            draw_text(4, controller_ui::display_x(j), value_width,
                      controller::target_name(controller_ui::display_targets()[j]), PairHeading, true);
        if(diagnostics==2) {
            draw_text(4,2,20,"SHARED MUTEX",PairMuted);
            auto row=[&](int line,const char *label,const auto &format) {
                draw_text(line,2,20,label,PairMuted);
                for(unsigned j=0;j<4;++j) {
                    const auto &n=view.nodes[controller_ui::display_node(j)]; const auto &m=n.shared_mutex;
                    const bool supported=controller_ui::diagnostic_supported(controller_ui::display_targets()[j],
                        controller_ui::Diagnostic::SharedMutex);
                    const bool valid=controller_ui::diagnostic_fresh(n,online,fresh) && m.valid;
                    draw_text(line,controller_ui::display_x(j),value_width,!supported?"N/A":valid?format(m):"--");
                }
            };
            row(5,"Mapping",[](const auto &m){return std::string(m.available?"AVAILABLE":"MISSING");});
            row(6,"Worker state",[](const auto &m){return std::string(m.activity==2?"HELD":m.activity==1?"WAITING":"IDLE");});
            draw_text(7,2,20,"Configured mode",PairMuted);
            draw_text(12,2,20,"Wait budget",PairMuted);
            for(unsigned j=0;j<4;++j) {
                const auto &n=view.nodes[controller_ui::display_node(j)]; const auto k=controller::index(controller::Knob::SharedMutex);
                const bool supported=controller_ui::diagnostic_supported(controller_ui::display_targets()[j],controller_ui::Diagnostic::SharedMutex);
                const bool valid=online&&fresh&&n.statuses[k]==controller::Status::Ok;
                const auto mode=n.values[k];
                draw_text(7,controller_ui::display_x(j),value_width,!supported?"N/A":!valid?"--":mode==0?"OFF":mode==1?"BLOCKING":mode==2?"TIMED":"--",PairHeading,true);
                draw_text(12,controller_ui::display_x(j),value_width,!supported?"N/A":!valid?"--":mode==0?"N/A":mode==1?"UNBOUNDED":mode==2?"50 ms":"--");
            }
            row(8,"Wait ms",[](const auto &m){return std::to_string(m.wait_ms);});
            row(9,"Max wait ms",[](const auto &m){return std::to_string(m.max_wait_ms);});
            row(10,"Hold ms",[](const auto &m){return std::to_string(m.hold_ms);});
            row(11,"Max hold ms",[](const auto &m){return std::to_string(m.max_hold_ms);});
            row(13,"Contentions",[](const auto &m){return std::to_string(m.contentions);});
            row(14,"Timeouts",[](const auto &m){return std::to_string(m.timeouts);});
            row(15,"Owner recoveries",[](const auto &m){return std::to_string(m.recoveries);});
            row(16,"Lock errors",[](const auto &m){return std::to_string(m.errors);});
            draw_text(18,2,width-4,"TIMED: 50 ms wait budget; BLOCKING: waits until lock or mode change",PairMuted);
            draw_text(19,2,width-4,"Latest/current and lifetime maxima; counters reset on service restart",PairMuted);
            draw_text(height-1,2,width-4,profile_message.empty()?"I Resource view | N/A = not applicable; -- = no fresh measurement":profile_message,PairMuted);
            refresh();return;
        }
        if (diagnostics) {
            auto value=[](std::uint32_t v) { return v==0xffffffffu?std::string("--"):std::to_string(v); };
            auto decimal=[&](std::uint32_t v,unsigned divisor) {
                if (v==0xffffffffu) return std::string("--");
                std::ostringstream out; out << std::fixed << std::setprecision(1) << double(v)/divisor; return out.str();
            };
            auto level=[](std::uint32_t l) { return l==3?"FAILED":l==2?"DEGRADED":l==1?"NORMAL":"UNKNOWN"; };
            using Diagnostic=controller_ui::Diagnostic;
            auto row=[&](int line,const char *label,const auto &format,Diagnostic metric=Diagnostic::JobWindow,bool focus=false) {
                draw_text(line,2,20,label,focus?PairHeading:PairMuted,focus);
                for (unsigned j=0;j<4;++j) {
                    const auto &n=view.nodes[controller_ui::display_node(j)]; const auto &d=n.cpu;
                    const bool supported=controller_ui::diagnostic_supported(controller_ui::display_targets()[j],metric);
                    const bool valid=controller_ui::diagnostic_fresh(n,online,fresh) &&
                        (metric!=Diagnostic::JobWindow || d.window_valid);
                    draw_text(line,controller_ui::display_x(j),value_width,!supported?"N/A":valid?format(d):"--");
                }
            };
            // Health and utilization from the Interference Monitor.
            row(5,"CPU health",[&](const auto &d){return std::string(level(d.cpu_level));},Diagnostic::BasicHealth);
            row(6,"RAM health",[&](const auto &d){return std::string(level(d.ram_level));},Diagnostic::BasicHealth);
            row(7,"CPU share",[&](const auto &d){return d.share==0xffffffffu ? std::string("--") : decimal(d.share,100)+"%";},Diagnostic::WorkerShare,true);
            // Counts in the latest reporting window / since service start.
            row(8,"Work misses / total",[&](const auto &d){return value(d.work_misses)+"/"+value(d.work_total);},Diagnostic::JobWindow,true);
            row(9,"Cycle misses / total",[&](const auto &d){return value(d.cycle_misses)+"/"+value(d.cycle_total);},Diagnostic::JobWindow,true);
            row(10,"Skipped / total",[&](const auto &d){return value(d.skipped)+"/"+value(d.skipped_total);});
            // Workload, reporting window and maximum overruns.
            row(11,"CPU workload",[&](const auto &d){return d.active?"ACTIVE":"IDLE/OFF";});
            row(12,"Period/deadline ms",[&](const auto &d){return value(d.period_ms)+"/"+value(d.deadline_ms);});
            row(13,"Samples/window ms",[&](const auto &d){return value(d.samples)+"/"+value(d.window_ms);});
            row(14,"Work/cycle max ms",[&](const auto &d){return value(d.max_work_overrun_ms)+"/"+value(d.max_cycle_overrun_ms);});
            // Scheduling and host delays.
            row(15,"Work off sum/max ms",[&](const auto &d){return value(d.off_ms)+"/"+value(d.max_off_ms);});
            row(16,"Runqueue sum/max ms",[&](const auto &d){return value(d.runqueue_ms)+"/"+value(d.max_runqueue_ms);});
            row(17,"Release late max ms",[&](const auto &d){return value(d.max_release_late_ms);});
            row(18,"Phase late max ms",[&](const auto &d){return value(d.phase_late_ms);});
            row(19,"Guest steal %",[&](const auto &d){return decimal(d.steal,100);});
            // Work miss rate and its time base.
            row(20,"Work misses/min",[&](const auto &d){return decimal(d.rate_tenths,10);});
            row(21,"Rate coverage s",[&](const auto &d){return decimal(d.coverage_ms,1000);});
            draw_text(height-1,2,width-4,profile_message.empty() ?
                      "Counts = window / since service start | N/A = not applicable | -- = unavailable" : profile_message,PairMuted);
            refresh(); return;
        }
        auto summary_line = [&](int line, const std::string &label,
                                controller::Knob knob) {
            draw_text(line, 2, 20, label, PairMuted);
            for (unsigned j=0; j<4; ++j) {
                const auto &n = view.nodes[controller_ui::display_node(j)];
                if(knob==controller::Knob::SharedMutex && !controller_ui::diagnostic_supported(controller_ui::display_targets()[j],controller_ui::Diagnostic::SharedMutex)) {
                    draw_text(line,controller_ui::display_x(j),value_width,"--");continue;
                }
                draw_text(line, controller_ui::display_x(j), value_width,
                          controller_ui::with_status(knob, n.values[controller::index(knob)],
                              controller_ui::display_targets()[j],
                              n.statuses[controller::index(knob)]));
            }
        };
        summary_line(5, "Memory max", controller::Knob::MemoryMax);
        summary_line(6, "CPUWeight", controller::Knob::CpuWeight);
        summary_line(7, "Allowed CPUs", controller::Knob::Affinity);
        draw_text(8, 2, 20, "Health / access", PairMuted);
        for (unsigned j=0; j<4; ++j) {
            const auto &n = view.nodes[controller_ui::display_node(j)];
            if(controller_ui::display_targets()[j]==controller::Target::Qm) {
                draw_text(8,controller_ui::display_x(j),value_width,controller_ui::qm_resource_access(n,online&&fresh));
                continue;
            }
            const char *name = !n.available ? "OFFLINE" :
                n.health == 4 ? "STALE" : n.health == 3 ? "FAILED" :
                n.health == 2 ? "DEGRADED" : n.health == 1 ? "NORMAL" : "WAITING";
            draw_text(8, controller_ui::display_x(j), value_width, name, n.health >= 2 ? PairWarning : PairGood);
        }
        draw_text(9, 2, 20, "Health / res age", PairMuted);
        for (unsigned j=0; j<4; ++j) {
            const auto age = view.nodes[controller_ui::display_node(j)].age_ms;
            const auto text = age == 0xffffffffu ? "--" :
                    std::to_string(age / 1000u) + "." +
                    std::to_string((age % 1000u) / 100u) + "s";
            draw_text(9, controller_ui::display_x(j), value_width, text);
        }
        summary_line(10, "Demo CPU ms", controller::Knob::DemoCpu);
        summary_line(11, "Demo RAM MiB", controller::Knob::DemoRam);
        summary_line(12, "Local mutex", controller::Knob::DemoMutex);
        summary_line(13, "RT priority", controller::Knob::RtPriority);
        summary_line(14, "Shared mutex", controller::Knob::SharedMutex);
        const controller_ui::TuningPage window(height,selected,centered);
        draw_text(15, 2, width - 4,
                  std::string("LIVE TUNING ") + (tune_mode ? "[EDIT]  " : "[VIEW]  ") +
                  window.label(centered)+"  PgUp/PgDn Page  Up/Down Select",
                  tune_mode ? PairWarning : PairMuted, true);
        const auto &items = controller_ui::rows();
        for (int i = window.first; i < window.end; ++i) {
            const auto &r = items[i];
            const auto current = controller_ui::current(view, r);
            const auto is_selected = static_cast<std::size_t>(i) == selected;
            const auto value = is_selected && editing ? proposed : current;
            const auto label = std::string(controller::target_name(r.target)) + " / " +
                               controller::knob_name(r.knob);
            draw_text(i - window.first + window.top + 16, 2, 39, (is_selected ? "> " : "  ") + label,
                      is_selected ? PairHeading : PairMuted, is_selected, is_selected);
            draw_text(i - window.first + window.top + 16, 43, 23,
                      is_selected && editing ? controller_ui::format(r.knob, value, r.target) :
                        controller_ui::with_status(r.knob, value, r.target,
                            view.nodes[static_cast<unsigned>(r.target)].statuses[
                                controller::index(r.knob)]),
                      is_selected && editing ? PairWarning : PairNormal,
                      is_selected, is_selected);
        }
        draw_text(height-6,2,width-4,"CPU/RAM/MUTEX = synthetic | RT needs CAP_SYS_NICE",PairMuted);
        if (!profile_message.empty()) draw_text(height - 5, 2, width - 4, profile_message, PairWarning);
        const auto &last_cmd = view.last;
        draw_text(height - 4, 2, width - 4,
                  std::string("Last: ") + controller::target_name(last_cmd.target) +
                  " / " + controller::knob_name(last_cmd.knob) +
                  " / " + controller::status_name(last_cmd.status),
                  last_cmd.status == controller::Status::Ok ? PairGood : PairWarning);
        const auto cpu_value = [](std::uint32_t v) {
            return v == 0xffffffffu ? "?" : std::to_string(v);
        };
        const char *mode = !online || !fresh || view.auto_enabled>1 ? "UNKNOWN" :
                           !view.auto_enabled ? "OFF" : view.auto_pending ? "ON / PENDING" :
                           view.auto_current == 0xffffffffu ? "ON / WAIT GET" :
                           view.auto_baseline != 0xffffffffu &&
                           view.auto_current < view.auto_baseline ? "ON / REDUCED" : "ON / BASELINE";
        draw_text(height - 3, 2, width - 4,
                  std::string("AUTO QM CPU: ") + mode + "  current=" +
                  cpu_value(view.auto_current) + "ms  baseline=" +
                  cpu_value(view.auto_baseline) + "ms", PairMuted);
        draw_text(height - 2, 2, width - 4,
                  std::string("Last automatic cause: ") +
                  controller_auto::reason_name(static_cast<controller_auto::Reason>(
                      view.auto_last_reason)) + "  " + cpu_value(view.auto_last_from) +
                  " -> " + cpu_value(view.auto_last_to) + " ms", PairMuted);
        draw_text(height - 1, 2, width - 4,
                  "Automatic reductions: " + std::to_string(view.automatic) +
                  "  recoveries: " + std::to_string(view.auto_restores) +
                  "  |  No automatic cgroup or RT tuning", PairMuted);
        refresh();
    }

private:
    mm_client_load::Snapshot client_load_;
    int actual_cpu_ = -1;
    controller_auth::Indicator controller_indicator_=controller_auth::Indicator::Hidden;
    WINDOW *video_window_ = nullptr;
    int video_rows_ = 0;
    int video_cols_ = 0;
    int next_video_pair_ = PairVideoFirst;
    std::map<std::pair<int, int>, short> video_pairs_;
    std::string drive_label_="WAIT", runner_label_, drive_warning_, presentation_notice_;
    parking::State parking_state_=parking::State::Inactive;
    bool default_colors_ = false;
    SCREEN *screen_ = nullptr;
    FILE *screen_output_ = nullptr;
    int saved_stdout_ = -1;
    int saved_stderr_ = -1;
    bool colors_ = false;
};

// Script commands are translated into precisely the same ncurses key events
// as physical input. The password prompt never receives scripted keys.
int demo_key(const std::string &name,wint_t &key) {
    if (name.size()==1) {key=static_cast<unsigned char>(name[0]);return OK;}
    if (name=="SPACE") {key=L' ';return OK;}
    if (name=="ENTER") {key=L'\n';return OK;}
    if (name=="ESC") {key=27;return OK;}
    if (name=="UP") key=KEY_UP;
    else if (name=="DOWN") key=KEY_DOWN;
    else if (name=="LEFT") key=KEY_LEFT;
    else if (name=="RIGHT") key=KEY_RIGHT;
    else if (name=="PAGEUP") key=KEY_PPAGE;
    else if (name=="PAGEDOWN") key=KEY_NPAGE;
    else if (name=="BACKSPACE") key=KEY_BACKSPACE;
    else return ERR;
    return KEY_CODE_YES;
}
// Inverse of demo_key for visible shortcuts. Do not copy arbitrary Unicode,
// control characters, resize notifications or unknown terminal sequences.
std::string input_key_name(int result,wint_t key) {
    if (result==OK) {
        if (key==L' ') return "SPACE";
        if (key==L'\n'||key==L'\r') return "ENTER";
        if (key==27) return "ESC";
        if (key==8||key==127) return "BACKSPACE";
        if ((key>=L'a'&&key<=L'z')||(key>=L'A'&&key<=L'Z')||
            (key>=L'0'&&key<=L'9')||key==L'+'||key==L'-'||key==L'_'||key==L'?')
            return std::string(1,static_cast<char>(key));
    } else if (result==KEY_CODE_YES) {
        using mm_client_load::Key;
        switch (mm_client_load::decode_key(result,key)) {
        case Key::CpuUp: return "SHIFT+UP";
        case Key::CpuDown: return "SHIFT+DOWN";
        case Key::RamUp: return "CTRL+UP";
        case Key::RamDown: return "CTRL+DOWN";
        default: break;
        }
        switch (key) {
        case KEY_UP: return "UP";
        case KEY_DOWN: return "DOWN";
        case KEY_LEFT: return "LEFT";
        case KEY_RIGHT: return "RIGHT";
        case KEY_PPAGE: return "PAGEUP";
        case KEY_NPAGE: return "PAGEDOWN";
        case KEY_ENTER: return "ENTER";
        case KEY_BACKSPACE: return "BACKSPACE";
        default: break;
        }
    }
    return {};
}
constexpr const char *kDemoDirectory="/etc/auto-apps/";
bool load_demo(const std::string &name,std::vector<demo_runner::Step> &steps,std::string &error) {
    if (!demo_runner::valid_name(name)) {error="Expected a .demo or .md filename, not a path";return false;}
    const auto path=std::string(kDemoDirectory)+name;
    const int fd=open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    struct stat st{};
    if (fd<0||fstat(fd,&st)!=0||!S_ISREG(st.st_mode)||st.st_size>1024*1024) {
        if (fd>=0) close(fd);
        error="Missing or invalid demo file: "+path;return false;
    }
    std::string contents; char buffer[4096]; ssize_t n;
    while ((n=read(fd,buffer,sizeof(buffer)))>0) {
        contents.append(buffer,static_cast<std::size_t>(n));
        if (contents.size()>1024*1024) {close(fd);error="Demo file too large";return false;}
    }
    close(fd);
    if (n<0) {error="Cannot read "+path;return false;}
    std::istringstream in(contents);
    return demo_runner::parse(in,name.substr(name.size()-3)==".md",steps,error);
}

void handle_key(wint_t key, bool &monitor_visible, bool &off_requested) {
    std::uint32_t method = 0;
    std::uint32_t argument = 0;
    switch (key) {
    case L'q': case L'Q':
        running.store(false);
        return;
    case L'm': case L'M':
        monitor_visible = !monitor_visible;
        return;
    case L'+':
        method = RADIO_CHANGE_VOLUME_METHOD_ID;
        argument = 10;
        break;
    case L'-':
        method = RADIO_CHANGE_VOLUME_METHOD_ID;
        argument = static_cast<std::uint32_t>(-10);
        break;
    case L' ':
        method = RADIO_SWITCH_STATION_METHOD_ID;
        break;
    case 27:
        method = RADIO_SET_PLAYING_METHOD_ID;
        argument = off_requested ? 1 : 0;
        off_requested = !off_requested;
        break;
    default:
        return;
    }
    app->send(new_request(method, argument));
}

// While a challenge is active, every key is handled by the password prompt,
// never by the radio/controller shortcut dispatcher.
bool password_enter(int result, wint_t key) {
    return (result == OK && (key == L'\n' || key == L'\r')) ||
           (result == KEY_CODE_YES && key == KEY_ENTER);
}
bool password_edit(controller_auth::Secret &input, int result, wint_t key) {
    if ((result == KEY_CODE_YES && key == KEY_BACKSPACE) ||
        (result == OK && (key == 8 || key == 127))) {
        input.backspace(); return true;
    }
    if (result == OK && key == 21) { input.clear(); return true; } // Ctrl+U
    if (result == OK && key >= 32) { input.append(key); return true; }
    return false;
}

bool read_new_password(const Terminal &terminal, controller_auth::Secret &input,
                       const std::string &title) {
    bool redraw = true, too_short = false;
    for (;;) {
        if (redraw) {
            terminal.render_password(title, input,
                input.invalid() ? "Invalid/too long input; clear and try again" :
                too_short ? "Enter at least 4 characters" : "4-128 printable ASCII characters");
            redraw = false;
        }
        wint_t key = 0;
        const int result = terminal.read_key(key);
        if (result == OK && key == 27) { input.clear(); return false; }
        if (password_enter(result, key)) {
            if (input.valid()) { flushinp(); return true; }
            too_short = true; redraw = true;
        } else if (password_edit(input, result, key)) {
            too_short = false; redraw = true;
        } else if (result == KEY_CODE_YES && key == KEY_RESIZE) {
            redraw = true;
        }
    }
}

int configure_controller_password() {
    const auto path = controller_auth::password_file();
    controller_auth::Verifier verifier;
    {
        Terminal terminal;
        if (!terminal.initialize(false)) return EXIT_FAILURE;
        controller_auth::Secret first, second;
        if (!read_new_password(terminal, first, "SET CONTROLLER PIN / PASSWORD") ||
            !read_new_password(terminal, second, "CONFIRM CONTROLLER PIN / PASSWORD"))
            return EXIT_FAILURE;
        if (first.matches(second)) verifier = controller_auth::Verifier::create(first);
    } // terminal restored and both plaintext buffers cleansed
    if (!verifier.configured()) {
        std::cerr << "Passwords did not match or password hashing failed; nothing changed.\n";
        return EXIT_FAILURE;
    }
    if (!controller_auth::store(path, verifier)) {
        std::cerr << "Could not store controller password verifier at " << path << "\n";
        return EXIT_FAILURE;
    }
    std::cout << "Controller password configured at " << path << "\n";
    return EXIT_SUCCESS;
}

bool controller_tuning_available() {
    std::lock_guard<std::mutex> lock(controller_mutex);
    return controller_online && controller_seen && controller_state.tuning_enabled &&
        std::chrono::steady_clock::now() - controller_received_at <= std::chrono::seconds(4);
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && std::strcmp(argv[1], "--set-controller-password") == 0)
        return configure_controller_password();
    if (argc==2 && std::strcmp(argv[1],"--list-demos")==0) {
        auto dir=opendir(kDemoDirectory);
        if (!dir) {std::cerr<<"Cannot open "<<kDemoDirectory<<'\n';return EXIT_FAILURE;}
        std::vector<std::string> names;
        while (auto entry=readdir(dir)) if (demo_runner::valid_name(entry->d_name)) names.push_back(entry->d_name);
        closedir(dir); std::sort(names.begin(),names.end());
        for (const auto &name:names) std::cout<<name<<'\n';
        return EXIT_SUCCESS;
    }
    std::string demo_name;
    bool check_only=false, dump_only=false, presentation_main=false, presentation_drive=false, automatic=false, guided=false;
    int exit_status=EXIT_SUCCESS;
    std::string exit_reason;
    if (argc==3 && (std::strcmp(argv[1],"--demo")==0||std::strcmp(argv[1],"--demo-guided")==0||std::strcmp(argv[1],"--check-demo")==0||
                   std::strcmp(argv[1],"--dump-demo")==0||std::strcmp(argv[1],"--presentation-main")==0||
                   std::strcmp(argv[1],"--demo-automatic")==0||std::strcmp(argv[1],"--presentation-main-automatic")==0)) {
        demo_name=argv[2];check_only=std::strcmp(argv[1],"--check-demo")==0;
        dump_only=std::strcmp(argv[1],"--dump-demo")==0;
        presentation_main=std::strcmp(argv[1],"--presentation-main")==0||std::strcmp(argv[1],"--presentation-main-automatic")==0;
        automatic=std::strcmp(argv[1],"--demo-automatic")==0||std::strcmp(argv[1],"--presentation-main-automatic")==0;
        guided=std::strcmp(argv[1],"--demo-guided")==0||std::strcmp(argv[1],"--presentation-main")==0;
    } else if (argc==2 && std::strcmp(argv[1],"--presentation-drive")==0) {
        presentation_drive=true;
    } else if (argc!=1) {
        std::cerr<<"Usage: multimedia-client [--set-controller-password | --list-demos | --demo FILE | --demo-guided FILE | --demo-automatic FILE | --check-demo FILE | --dump-demo FILE]\n";
        return EXIT_FAILURE;
    }
    std::vector<demo_runner::Step> demo_steps; std::string demo_error;
    if(presentation_drive) demo_steps={{demo_runner::Ms(0),"DRIVE:SLOW"},{demo_runner::Ms(0),"WAIT:SLOW"}};
    else if(!demo_name.empty() && !load_demo(demo_name,demo_steps,demo_error)) {
        std::cerr<<demo_error<<'\n';return EXIT_FAILURE;
    }
    if (check_only) {std::cout<<demo_name<<": "<<demo_steps.size()<<" commands OK\n";return EXIT_SUCCESS;}
    if (dump_only) {
        if(!demo_steps.empty() && demo_steps.front().fixed_timeline) std::cout<<"# auto-apps-controls: 4\n";
        for(const auto &step:demo_steps) std::cout<<step.at.count()<<" "<<step.key<<'\n';
        return EXIT_SUCCESS;
    }
    // Host instructions are never executed in QM. Only the opt-in Root
    // supervisor can continue after a confirmed Park handoff (exit 42).
    auto host=std::find_if(demo_steps.begin(),demo_steps.end(),[](const auto &step){return demo_runner::host_action(step.key);});
    if(presentation_main && host==demo_steps.end()) {std::cerr<<"No HOST tail in presentation\n";return EXIT_FAILURE;}
    if(host!=demo_steps.end()) {
        const auto at=host->at; const bool fixed=host->fixed_timeline;
        demo_steps.erase(host,demo_steps.end());
        demo_steps.push_back({at,"HANDOFF",fixed});
    }
    const bool demo_loaded=!demo_steps.empty();
    // Optional, run-specific audio notifications. This is only an output
    // channel in QM; it cannot authorize host actions or accept commands.
    int chapter_fd=-1;
    if(presentation_main && automatic) {
        if(const char *id=std::getenv("AUTO_APPS_PRESENTATION_RUN_ID")) {
            const std::string token(id);
            if(token.size()!=32 || !std::all_of(token.begin(),token.end(),[](char c){
                return (c>='0'&&c<='9')||(c>='a'&&c<='f');
            })) {std::cerr<<"Invalid presentation run ID\n";return EXIT_FAILURE;}
            const std::string path="/tmp/auto-apps-presentation-"+token+".events";
            chapter_fd=open(path.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
            if(chapter_fd<0) {std::cerr<<"Cannot create presentation event channel\n";return EXIT_FAILURE;}
        }
    }
    bool chapter_event_error=false;
    const bool unattended=demo_loaded && !guided;
    demo_runner::Runner runner(std::move(demo_steps),unattended);
    if (!setup_vsomeip()) {
        std::cerr << "Couldn't initialize the multimedia client\n";
        return EXIT_FAILURE;
    }

    {
        Terminal terminal;
        if (!terminal.initialize()) {
            std::cerr << "Couldn't initialize ncursesw\n";
            return EXIT_FAILURE;
        }

        std::thread vsomeip_thread([] {
            app->start();
            running.store(false);
        });

        mm_client_load::Load client_load;
        mm_client_load::CpuSampler client_cpu;
        bool monitor_visible = false;
        controller_auth::Gate controller_gate(
            controller_auth::Verifier::load(controller_auth::password_file()));
        int controller_diagnostics = 0;
        bool controller_editing = false;
        std::size_t controller_selected = 0;
        bool controller_centered=false;
        controller_ui::TuningTour tuning_tour;
        std::uint32_t controller_proposed = 0;
        std::uint32_t controller_serial = static_cast<std::uint32_t>(
            std::chrono::steady_clock::now().time_since_epoch().count()) & 0x3fffffffu;
        controller_ui::Profiles profiles;
        std::uint64_t persisted_generation=0;
        std::string tuning_message;
        std::uint32_t controller_rendered_sequence = 0;
        drive::Journey journey;
        mm_input::Status input_status;
        drive::StopGesture stop_gesture;
        bool help_visible=false;
        drive::Session drive_session(controller_serial ^ 0x80000000u);
        bool video_visible = false;
        bool overlay_was_visible = false;
        // A structured command remains outstanding until its correlated
        // response and, for SET, the effective value have been observed.
        controller::Command script_set{};
        bool script_profile=false, handoff=false, drive_autostarted=false;
        std::uint64_t script_profile_generation=0;
        demo_runner::Time script_set_deadline{};
        std::string script_error, script_notice, script_set_label, sync_label;
        mm_slide::Client slides(slide_inbox,send_slide);
        measurement::Client measurements(measurement_inbox,send_measurement);
        bool auto_auth_pending=false,auto_auth_started=false;
        demo_runner::Time auto_auth_due{};
        demo_runner::Ms auto_auth_anchor{};
        std::string pending_chapter, render_chapter;
        demo_runner::Ms render_chapter_anchor{};
        demo_runner::Time hold_started{};
        bool hold_active=false;
        std::string rendered_view, held_view;
        auto trace=[&](demo_runner::Time now,const std::string &event,const std::string &detail) {
            // stdout/stderr are redirected by Terminal to the client log, not the UI.
            std::clog<<"PRESENTATION TRACE monotonic_ms="<<std::chrono::duration_cast<demo_runner::Ms>(now.time_since_epoch()).count()
                <<" timeline_ms="<<runner.elapsed(now).count()<<" "<<event<<" "<<detail<<std::endl;
            if(chapter_fd>=0 && event=="CHAPTER_READY") {
                const std::string line=detail+"\n";
                if(write(chapter_fd,line.data(),line.size())!=static_cast<ssize_t>(line.size())) chapter_event_error=true;
            }
        };
        auto script_abort=[&](std::string why) {
            trace(demo_runner::Clock::now(),"ABORT",why);
            script_error=why; runner.abort(); sync_label.clear();
            script_set={}; script_profile=false; handoff=false; slides.reset();
            hold_active=false;pending_chapter.clear();render_chapter.clear();auto_auth_pending=false;auto_auth_started=false;if(controller_gate.prompting())controller_gate.cancel();measurements.cancel(demo_runner::Clock::now());script_notice="Presentation aborted: "+why;
            if(profiles.open()) profiles.cancel();
            journey.manual(drive::Mode::Parking);
            drive_session.select(journey.mode(),true);
            tuning_message="Presentation aborted: "+why;
        };
        bool last_media_active = false;
        auto last_media_report = std::chrono::steady_clock::time_point{};
        // The supervised driving pane should show the station and song immediately.
        bool off_requested = !presentation_drive;
        std::uint64_t radio_session = 0;
        mm_stream::Player video(video_inbox,send_video_command);
        std::uint64_t rendered_generation = static_cast<std::uint64_t>(-1);
        std::uint64_t rendered_sensor_generation = static_cast<std::uint64_t>(-1);
        bool redraw = true;
        auto last_rendered = std::chrono::steady_clock::time_point{};
        const auto start_deadline=demo_runner::Clock::now()+std::chrono::seconds(60);
        while (running.load()) {
            ClientState before_input;
            {
                std::lock_guard<std::mutex> lock(state_mutex);
                before_input = state;
            }
            // A new interactive session starts off even if the previous
            // client quit during playback. Restore the user's choice on reconnect.
            if (before_input.radio.availability == Availability::Available &&
                radio_session != before_input.radio_session) {
                radio_session = before_input.radio_session;
                app->send(new_request(RADIO_SET_PLAYING_METHOD_ID, off_requested ? 0 : 1));
            }
            const auto input_now = std::chrono::steady_clock::now();
            bool drive_online, link_lost;
            parking::State pa_state;
            std::vector<drive::Command> replies;
            {
                std::lock_guard<std::mutex> lock(controller_mutex);
                drive_online=controller_online;
                pa_state=parking_report.sequence && input_now-parking_received_at<=std::chrono::seconds(1)?
                    parking_report.state:parking::State::Fault;
                link_lost=drive_link_lost;drive_link_lost=false;replies.swap(drive_replies);
            }
            const bool drive_ready=drive_online&&before_input.engine.availability==Availability::Available&&
                before_input.motion_fresh(input_now)&&before_input.direction!=Direction::Unknown;
            const drive::Mode actual_mode=before_input.direction==Direction::Reverse?drive::Mode::Reverse:
                before_input.direction==Direction::Fast?drive::Mode::Fast:
                before_input.direction==Direction::Slow?drive::Mode::Slow:
                before_input.direction==Direction::Halt?drive::Mode::Halt:drive::Mode::Parking;
            if (link_lost&&drive_session.active()) drive_session.fail("OFFLINE");
            if (drive_session.expired(input_now)) drive_session.fail("TIMEOUT");
            if ((!drive_ready||link_lost) && drive_session.active() && !drive_session.parking_requested())
                drive_session.fail("OFFLINE");
            if ((!drive_ready||link_lost) && (runner.active()||runner.state()==demo_runner::Runner::State::Paused)) script_abort("drive link or telemetry lost");
            for (const auto &reply:replies) redraw|=drive_session.observe(reply);
            // A confirmed assist stop is a normal completion of Reverse, not
            // a lost command. The UI still uses actual Halt for manual steps.
            const bool assist_stop=pa_state==parking::State::Blocked &&
                actual_mode==drive::Mode::Halt && before_input.motion.stopped && !before_input.motion.emergency;
            const auto session_mode=assist_stop && journey.mode()==drive::Mode::Reverse?drive::Mode::Reverse:actual_mode;
            if(drive_ready && assist_stop && drive_session.active() && !drive_session.changing() && journey.finish_reverse(input_now))
                drive_session.select(journey.mode());
            // Do not advance the automatic phase clock while the Guardian is
            // mediating a transition or while Halt is still braking.
            const bool settled=drive_ready && !before_input.motion.emergency &&
                !drive_session.awaiting_telemetry(session_mode) &&
                (actual_mode!=drive::Mode::Halt || before_input.motion.stopped);
            if (drive_session.active()&&journey.advance(input_now,settled)) drive_session.select(journey.mode());
            drive::Command outgoing;
            if (drive_session.tick(input_now,drive_online&&(drive_ready||drive_session.parking_requested()),outgoing)) send_drive(outgoing);
            if (!drive_session.error().empty()) {
                journey.manual(drive::Mode::Parking);
                if (runner.active()||runner.state()==demo_runner::Runner::State::Paused) script_abort("drive session failed");
            }
            bool sensor_camera_active;
            { std::lock_guard<std::mutex> lock(sensors_mutex);
              sensor_camera_active=sensor_view.camera_state(input_now)==sensors::CameraState::Active; }
            const bool camera_before_input = sensors::show_reverse_camera(
                    before_input.reversing_now(input_now)||sensor_camera_active||assist_stop,
                    monitor_visible || slides.visible(), video_visible);
            const bool blocked_before_input = before_input.video_blocked();
            terminal.set_input_timeout((controller_gate.visible() || controller_gate.prompting()) ? kRefreshMs :
                    camera_before_input ? kCameraRefreshMs :
                    (video_visible && !blocked_before_input
                     ? video.wait_ms(std::chrono::steady_clock::now()) : kRefreshMs));
            wint_t key = 0;
            int result = terminal.read_key(key);
            const auto key_now=std::chrono::steady_clock::now();
            bool injected=false;
            const bool live_tuning_available=controller_tuning_available();
            const bool tuning_available = controller_gate.visible() && live_tuning_available;
            const bool script_granted=controller_gate.tuning_granted() && live_tuning_available && !controller_gate.prompting();
            bool command_pending;
            {
                std::lock_guard<std::mutex> lock(controller_mutex);
                if (controller_changes.expire(input_now)) {
                    tuning_message="SET confirmation timed out; inspect live values before saving.";
                    redraw=true;
                }
                command_pending=controller_changes.pending();
            }
            // Keep the session grant across transient disconnects; never submit
            // a stale edit. Fresh server telemetry is still required for SET.
            if (!tuning_available && profiles.open()) { profiles.unavailable(); redraw=true; }
            if (!tuning_available && controller_editing) {
                controller_editing = false;
                controller_proposed = 0;
                redraw = true;
            }
            controller::Snapshot script_ctrl;
            bool script_ctrl_fresh;
            {
                std::lock_guard<std::mutex> lock(controller_mutex);
                script_ctrl=controller_state;
                script_ctrl_fresh=controller_online && controller_seen &&
                    key_now-controller_received_at<=std::chrono::seconds(4);
            }
            // Fail closed on a denied SET, read-back mismatch or profile
            // failure. A successful send is not a successful experiment.
            if((runner.active()||runner.state()==demo_runner::Runner::State::Paused) && script_set.serial) {
                const auto &ack=script_ctrl.last;
                if(key_now>=script_set_deadline) script_abort("SET confirmation timed out");
                else if(!command_pending && ack.serial==script_set.serial && ack.status!=controller::Status::Pending) {
                    if(ack.status!=controller::Status::Ok || ack.target!=script_set.target || ack.knob!=script_set.knob ||
                       ack.value!=script_set.value) script_abort("SET rejected or read-back mismatch");
                    else if(script_ctrl_fresh) {
                        bool effective=false;
                        if(script_set.target==controller::Target::Controller)
                            effective=script_ctrl.auto_enabled==script_set.value;
                        else {
                            const auto &node=script_ctrl.nodes[static_cast<unsigned>(script_set.target)];
                            const auto k=controller::index(script_set.knob);
                            effective=node.statuses[k]==controller::Status::Ok && node.values[k]==script_set.value;
                        }
                        if(effective) {
                            script_notice="CONFIRMED "+script_set_label;
                            tuning_message=script_notice;trace(key_now,"ACK",script_set_label);script_set={};redraw=true;
                        }
                    }
                }
            }
            if((runner.active()||runner.state()==demo_runner::Runner::State::Paused) && script_profile && !profiles.open()) {
                if(profiles.persisted_generation()==script_profile_generation) script_abort("profile operation failed");
                else {script_profile=false;script_notice=profiles.message();trace(key_now,"PROFILE_CONFIRMED",script_notice);redraw=true;}
            }
            const auto recording_slot=measurements.slot();
            if(measurements.active()) {
                // The Controller owns the interval. The client only tracks its
                // admission, generation and final state; it never aggregates.
                auto outcome=measurements.poll(key_now,script_ctrl_fresh);
                if(outcome==measurement::Client::Tick::Invalid)script_abort(measurements.error());
                else if(outcome==measurement::Client::Tick::Complete){
                    script_notice="CAPTURED CELL-"+std::to_string(recording_slot);
                    trace(key_now,"CAPTURE",script_notice);redraw=true;
                }
            }
            redraw|=slides.poll(key_now,before_input.radio.availability==Availability::Available);
            if(!slides.error().empty() && (runner.active()||runner.state()==demo_runner::Runner::State::Paused))script_abort(slides.error());
            if((presentation_drive||automatic) && !drive_autostarted && runner.state()==demo_runner::Runner::State::Ready) {
                const bool ready=drive_ready && actual_mode==drive::Mode::Parking && before_input.motion.stopped &&
                    before_input.radio.availability==Availability::Available && (presentation_drive ||
                    (script_ctrl_fresh && before_input.volume_received && before_input.radio_health_seen &&
                     before_input.engine_health_seen && before_input.sensors_health_seen &&
                     before_input.sensors.availability==Availability::Available));
                if(ready) {
                    drive_autostarted=true;runner.toggle(key_now);trace(key_now,"START_OR_RESUME","automatic");
                    if(!presentation_drive) {render_chapter="CLIENT_START";render_chapter_anchor=demo_runner::Ms(0);}
                    redraw=true;
                } else if(key_now>=start_deadline) script_abort("automatic start: no confirmed PARK and ready services within 60s");
            }
            if(chapter_event_error && runner.state()!=demo_runner::Runner::State::Aborted)
                script_abort("presentation audio event channel failed");
            if((presentation_drive || presentation_main || automatic) && runner.state()==demo_runner::Runner::State::Aborted) {
                exit_status=EXIT_FAILURE;exit_reason=script_error.empty()?"Presentation aborted":script_error;running.store(false);
            }
            auto wait_condition=[&](const std::string &action) {
                std::uint32_t seconds; unsigned slot; demo_runner::MeasurementCue measure;
                mm_slide::Request slide_request;bool prefetch=false;
                if(demo_runner::tuning_tour(action,seconds)) {
                    if(rendered_view!="RESOURCE" || !controller_gate.can_tune(tuning_available)) {
                        tuning_tour.height=0;
                        return false;
                    }
                    const bool done=tuning_tour.tick(getmaxy(stdscr),runner.elapsed(key_now).count(),
                                                     seconds*1000,!runner.waiting());
                    if(!runner.waiting() || controller_selected!=static_cast<std::size_t>(tuning_tour.selected))
                        trace(key_now,"TUNING_PAGE",controller_ui::TuningPage(tuning_tour.height,tuning_tour.selected).label(false));
                    controller_selected=tuning_tour.selected;
                    controller_centered=false; controller_editing=false;
                    return done;
                }
                if(demo_runner::hold_action(action,seconds)) {
                    // A completed render is required, not just a VIEW dispatch.
                    // Restart the hold if an overlay changes the visible view.
                    if(rendered_view.empty() || rendered_view=="AUTH" || rendered_view=="PROFILES" || rendered_view=="SMALL_TERMINAL" || rendered_view=="SLIDE_PENDING" || (slides.visible()&&rendered_view!="SLIDE:"+slides.name())) {
                        hold_active=false;return false;
                    }
                    if(!hold_active || held_view!=rendered_view) {
                        hold_active=true;hold_started=key_now;held_view=rendered_view;trace(key_now,"HOLD_START",action+" "+held_view);
                    }
                    return key_now-hold_started>=std::chrono::seconds(seconds);
                }
                if(demo_runner::measurement_wait(action,slot)) return measurements.complete(slot);
                if(demo_runner::measure_action(action,measure)) return settled && script_ctrl_fresh && !measurements.active() && !slides.busy();
                if(mm_slide::action(action,slide_request,prefetch))return !measurements.active() && !slides.busy();
                if(action=="WAIT:READY") return drive_ready && script_ctrl_fresh && before_input.volume_received &&
                    before_input.radio_health_seen && before_input.engine_health_seen && before_input.sensors_health_seen &&
                    before_input.radio.availability==Availability::Available && before_input.sensors.availability==Availability::Available;
                if(action=="WAIT:PARK" || action=="HANDOFF") return settled && actual_mode==drive::Mode::Parking && before_input.motion.stopped;
                if(action=="WAIT:HALT") return settled && actual_mode==drive::Mode::Halt && before_input.motion.stopped;
                if(action=="WAIT:SLOW") return settled && actual_mode==drive::Mode::Slow && before_input.motion.speed_mm_s>0;
                if(action=="WAIT:FAST") return settled && actual_mode==drive::Mode::Fast;
                if(action=="WAIT:REVERSE") return settled && actual_mode==drive::Mode::Reverse;
                if(action=="WAIT:PA_STOP") return settled && assist_stop;
                if(action=="WAIT:CAMERA") {
                    std::lock_guard<std::mutex> lock(sensors_mutex);
                    return camera_before_input && sensor_view.fresh_frame(key_now)!=nullptr;
                }
                if(action=="WAIT:CAMERA_CLEAR") return !camera_before_input && !sensor_camera_active &&
                    pa_state==parking::State::Inactive;
                if(action=="WAIT:VOLUME_60") return before_input.volume_received && before_input.volume==60;
                if(action=="WAIT:VOLUME_30") return before_input.volume_received && before_input.volume==30;
                if(action=="VOLUME:60") return before_input.volume_received && actual_mode==drive::Mode::Parking;
                if(action=="CHECK:FACTORY") {
                    if(!script_ctrl_fresh) return false;
                    using T=controller::Target; using K=controller::Knob;
                    const auto &qm=script_ctrl.nodes[static_cast<unsigned>(T::Qm)];
                    if(qm.statuses[controller::index(K::CpuWeight)]!=controller::Status::Ok) return false;
                    for(auto target:{T::Engine,T::Multimedia}) {
                        const auto &node=script_ctrl.nodes[static_cast<unsigned>(target)];
                        for(auto knob:{K::Affinity,K::DemoCpu,K::DemoMutex,K::SharedMutex,K::RtPriority})
                            if(node.statuses[controller::index(knob)]!=controller::Status::Ok) return false;
                        if(!node.cpu.period_ms || node.parent_mask==0xffffffffu) return false;
                    }
                }
                if(action=="RESET") {
                    auto fresh=[&](const ServiceStatus &svc,bool seen,auto at) {
                        return seen && key_now-at<=std::chrono::seconds(4) && svc.availability==Availability::Available &&
                            svc.cpu_metrics.available && svc.overruns.seen;
                    };
                    return fresh(before_input.radio,before_input.radio_health_seen,before_input.radio_health_at) &&
                        fresh(before_input.engine,before_input.engine_health_seen,before_input.engine_health_at) &&
                        fresh(before_input.sensors,before_input.sensors_health_seen,before_input.sensors_health_at);
                }
                if(action=="WAIT:VIDEO_CATALOG") return video_visible && !video.entries().empty();
                if(action=="WAIT:VIDEO_FRAME") return video_visible && video.playing() && video.frame()!=nullptr &&
                    !camera_before_input && !blocked_before_input;
                return true;
            };
            // D/A are physical-only runner controls, outside text/modal input.
            // Only scripted VIEW/TUNE may use the demo default credential.
            if (controller_gate.prompting() && runner.active() && !auto_auth_pending) {
                if(unattended) script_abort("unexpected interactive authentication");
                else {sync_label="OPERATOR_AUTH"; runner.pause(key_now);trace(key_now,"PAUSE_AUTH",sync_label);}
                redraw=true;
            }
            const bool text_entry=controller_gate.prompting()||profiles.mode()==controller_ui::Profiles::Mode::Name;
            const bool physical_stop=!text_entry&&result==OK&&(key==L's'||key==L'S');
            bool emergency=false;
            if (physical_stop) emergency=stop_gesture.press(key==L'S',key_now);
            else if (result!=ERR && !(result==KEY_CODE_YES&&key==KEY_RESIZE)) stop_gesture.clear();
            input_status.observe(emergency && key==L's' ? "sss" : input_key_name(result,key),text_entry);
            // The Root fault-test client has one fixed task. Any operator
            // input (except resize) cancels it rather than changing the
            // driving state while the supervisor is preparing the fault.
            if((presentation_drive || (unattended && runner.active())) && result!=ERR && !(result==KEY_CODE_YES&&key==KEY_RESIZE)) {
                script_abort(presentation_drive?"operator cancelled fault test":"operator cancelled automatic demo");result=ERR;redraw=true;
            } else if (!text_entry && result==OK && (key==L'a'||key==L'A')) {
                if (demo_loaded) {
                    runner.abort(); sync_label.clear(); script_set={}; script_profile=false; handoff=false; slides.reset();measurements.cancel(demo_runner::Clock::now());hold_active=false; journey.manual(drive::Mode::Parking);
                    if (profiles.open()) profiles.cancel();
                    drive_session.select(journey.mode()); help_visible=false; redraw=true;
                }
                result=ERR;
            } else if (!text_entry && !profiles.open() && result==OK && (key==L'd'||key==L'D')) {
                if (demo_loaded) {
                    if (runner.active()) {
                        if(measurements.active()) script_abort("measurement interrupted by operator");
                        else {runner.toggle(key_now);sync_label="OPERATOR";hold_active=false;trace(key_now,"PAUSE","operator");}
                    }
                    else if (drive_ready && (runner.state()==demo_runner::Runner::State::Paused ||
                            (!controller_gate.visible()&&!monitor_visible&&!video_visible&&
                             actual_mode==drive::Mode::Parking&&!drive_session.changing()))) {
                        drive_session.clear_error();
                        if(runner.state()!=demo_runner::Runner::State::Paused) {
                            script_error.clear();script_notice.clear();script_set={}; script_profile=false; handoff=false;
                            slides.reset();measurements.reset();hold_active=false;
                        }
                        runner.toggle(key_now);trace(key_now,"START_OR_RESUME",sync_label);sync_label.clear(); help_visible=false;
                    }
                    redraw=true;
                }
                result=ERR;
            } else if (result==ERR && runner.time_due(key_now) && !controller_gate.prompting() && (render_chapter.empty() ||
                        (runner.peek()->at==render_chapter_anchor &&
                         ((render_chapter=="CPU" && runner.peek()->key=="SLIDE:cpu") ||
                          (render_chapter=="PROFILES" && runner.peek()->key=="VIEW:RESOURCE") ||
                          (render_chapter=="DEPLOYMENT" && runner.peek()->key=="SLIDE:deployment"))))) {
                const auto action=runner.peek()->key;
                const bool fixed=runner.peek()->fixed_timeline;
                const bool late=(fixed||unattended) && runner.pause_if_late(key_now);
                if(late) {
                    const auto why="LATE "+action+" @"+std::to_string(runner.peek()->at.count()/1000)+"s";
                    if(unattended) {
                        if(runner.recover_late(key_now)) trace(key_now,"AUTO_RESYNC",why);
                        else script_abort(why+"; chapter timing budget exceeded");
                    } else {sync_label=why;trace(key_now,"PAUSE_LATE",sync_label);}
                    redraw=true;
                }
                const bool transport_settled=drive_ready && !drive_session.awaiting_telemetry(session_mode) &&
                    (actual_mode!=drive::Mode::Halt || before_input.motion.stopped);
                // A background SET may keep the monitor or diagnostics on screen.
                // No additional command may overlap the outstanding request.
                const bool ready=!late && transport_settled && !command_pending && !script_set.serial && !script_profile && !slides.loading() &&
                    (!profiles.open()||(!demo_runner::structured_valid(action) && !demo_runner::v4_action(action) &&
                     (profiles.mode()==controller_ui::Profiles::Mode::Name||profiles.mode()==controller_ui::Profiles::Mode::Select))) &&
                    wait_condition(action);
                if(late) { /* deliberate resynchronization, not a backlog */ }
                else if(!ready) {
                    if(!runner.waiting()) trace(key_now,"WAIT_BEGIN",action);
                    if(!runner.defer(key_now)) script_abort("timeout waiting for "+action);
                    redraw=true;
                } else {
                    std::string next_key;
                    const auto planned=runner.peek()->at.count();
                    if (runner.due(key_now,next_key)) {
                        trace(key_now,"CUE","planned_ms="+std::to_string(planned)+" "+next_key);
                        injected=true;redraw=true;
                        input_status.observe(next_key,text_entry);
                        using T=controller::Target; using K=controller::Knob;
                        controller::Command cmd; demo_profiles::Operation op; std::string profile_name;
                        std::uint32_t hold_seconds; demo_runner::MeasurementCue measure; mm_slide::Request slide_request; bool prefetch=false;
                        if(demo_runner::tuning_tour(next_key,hold_seconds)) { tuning_tour.height=0; }
                        else if(next_key=="FOCUS:MULTIMEDIA:CPU_MS") {
                            const auto index=controller_ui::tuning_index(T::Multimedia,K::DemoCpu);
                            if(!controller_gate.can_tune(tuning_available) || controller_diagnostics ||
                               index==controller_ui::rows().size()) script_abort("Resource Guard tuning view required");
                            else {
                                controller_selected=index; controller_centered=true;
                                controller_editing=false; controller_proposed=0;
                            }
                        }
                        else if(demo_runner::hold_action(next_key,hold_seconds)) {hold_active=false;}
                        else if(demo_runner::sync_action(next_key)) {
                            sync_label=next_key=="SYNC"?"MANUAL":next_key.substr(5);
                            trace(key_now,"SYNC",sync_label);
                            if(unattended) {
                                render_chapter=sync_label;render_chapter_anchor=demo_runner::Ms(planned);sync_label.clear();
                            } else runner.chapter(key_now,demo_runner::Ms(planned));
                        }
                        else if(mm_slide::action(next_key,slide_request,prefetch)) {
                            // Pin generations started in this run. An untouched cell
                            // requests the latest Root record (also after client restart).
                            // Prefetch only immutable, pinned measurement generations.
                            if(!measurements.bind(slide_request.cells)||(prefetch&&std::any_of(slide_request.cells.begin(),slide_request.cells.end(),[](measurement::Ref r){return !r.generation;}))||!slides.request(slide_request,prefetch,key_now))script_abort("slide request rejected: "+next_key);
                            else if(!prefetch){
                                help_visible=false;controller_gate.close();monitor_visible=false;controller_diagnostics=0;
                                if(video_visible)video.stop();video_visible=false;
                                rendered_view.clear();hold_active=false;
                            }
                        }
                        else if(demo_runner::measure_action(next_key,measure)) {
                            if(!script_granted || !measurements.start(measure.cell,measure.duration_ms,measure.label,key_now))script_abort("measurement start rejected");
                            else {script_notice="RECORDING CELL-"+std::to_string(measure.cell)+" / "+std::to_string(measure.duration_ms/1000)+"s";trace(key_now,"MEASURE_START",next_key);}
                        }
                        else if(next_key.rfind("WAIT:",0)==0) { /* telemetry predicate already verified */ }
                        else if(next_key=="HANDOFF") handoff=true;
                        else if(next_key=="RADIO:ON") {
                            app->send(new_request(RADIO_SET_PLAYING_METHOD_ID,1));off_requested=false;
                        } else if(next_key=="VOLUME:60") {
                            const auto delta=60-static_cast<int>(before_input.volume);
                            if(delta) app->send(new_request(RADIO_CHANGE_VOLUME_METHOD_ID,static_cast<std::uint32_t>(delta)));
                        }
                        else if(next_key=="CHECK:FACTORY") {
                            auto matches=[&](T target,K knob,std::uint32_t expected) {
                                const auto &n=script_ctrl.nodes[static_cast<unsigned>(target)];
                                auto k=controller::index(knob);
                                return n.statuses[k]==controller::Status::Ok&&n.values[k]==expected;
                            };
                            if(!script_ctrl_fresh || !script_ctrl.tuning_enabled || script_ctrl.auto_enabled!=0 ||
                                !matches(T::Qm,K::CpuWeight,0)||!matches(T::Engine,K::Affinity,2)||
                                !matches(T::Multimedia,K::Affinity,2)||!matches(T::Engine,K::DemoCpu,80)||
                                !matches(T::Multimedia,K::DemoCpu,25)||!matches(T::Engine,K::DemoMutex,0)||
                                !matches(T::Multimedia,K::DemoMutex,0)||!matches(T::Engine,K::SharedMutex,0)||
                                !matches(T::Multimedia,K::SharedMutex,0)||!matches(T::Engine,K::RtPriority,0)||
                                (script_ctrl.nodes[static_cast<unsigned>(T::Multimedia)].parent_mask&3u)!=3u ||
                                script_ctrl.nodes[static_cast<unsigned>(T::Engine)].cpu.period_ms!=100 ||
                                script_ctrl.nodes[static_cast<unsigned>(T::Multimedia)].cpu.period_ms!=100)
                                script_abort("factory experiment settings required");
                        } else if(next_key.rfind("DRIVE:",0)==0) {
                            drive::Mode desired;
                            // Same adjacent transition policy as the keyboard.
                            // Explicit HALT also acknowledges a protective stop.
                            if(!demo_runner::drive_action(next_key,desired) ||
                               !demo_runner::drive_allowed(actual_mode,desired,before_input.motion.emergency,assist_stop))
                                script_abort("invalid drive transition: "+next_key);
                            else {journey.manual(desired);drive_session.select(desired);}
                        } else if(next_key.rfind("VIEW:",0)==0) {
                            slides.clear();
                            help_visible=false;controller_editing=false;controller_proposed=0;
                            if(next_key=="VIEW:RESOURCE"||next_key=="VIEW:CPU"||next_key=="VIEW:MUTEX") {
                                controller_gate.begin_open();
                                if(controller_gate.prompting()){auto_auth_pending=true;auto_auth_started=false;auto_auth_due=key_now+std::chrono::seconds(2);}
                                controller_diagnostics=next_key=="VIEW:CPU"?1:next_key=="VIEW:MUTEX"?2:0;
                                controller_selected=0;controller_centered=false;
                                const bool chapter=runner.consume_auth_sync(key_now,demo_runner::Ms(planned),"CONTROLLER_PIN");
                                if(chapter) {
                                    trace(key_now,"CUE","planned_ms="+std::to_string(planned)+" SYNC:CONTROLLER_PIN");
                                    sync_label="CONTROLLER_PIN";trace(key_now,"SYNC",sync_label);
                                    if(unattended) {
                                        if(controller_gate.prompting()) {pending_chapter=sync_label;auto_auth_anchor=demo_runner::Ms(planned);}
                                        else {render_chapter=sync_label;render_chapter_anchor=demo_runner::Ms(planned);}
                                        sync_label.clear();
                                    }
                                } else if(controller_gate.prompting()) {
                                    if(unattended) {auto_auth_anchor=demo_runner::Ms(planned);pending_chapter.clear();}
                                    else {sync_label="OPERATOR_AUTH";runner.pause_at(key_now,demo_runner::Ms(planned));trace(key_now,"PAUSE_AUTH",sync_label);}
                                }
                            } else {
                                controller_gate.close();controller_diagnostics=0;
                                monitor_visible=next_key=="VIEW:MONITOR";
                                if(next_key=="VIEW:VIDEO") {if(!video_visible) video.browse();video_visible=true;}
                                else {if(video_visible) video.stop();video_visible=false;}
                            }
                        } else if(next_key=="TUNE") {
                            if(!tuning_available) script_abort("tuning unavailable");
                            else {
                                controller_gate.begin_tune(tuning_available);
                                if(controller_gate.prompting()){auto_auth_pending=true;auto_auth_started=false;auto_auth_due=key_now+std::chrono::seconds(2);}
                                const bool chapter=runner.consume_auth_sync(key_now,demo_runner::Ms(planned),"TUNING_PIN");
                                if(chapter) {
                                    trace(key_now,"CUE","planned_ms="+std::to_string(planned)+" SYNC:TUNING_PIN");
                                    sync_label="TUNING_PIN";trace(key_now,"SYNC",sync_label);
                                    if(unattended) {
                                        if(controller_gate.prompting()) {pending_chapter=sync_label;auto_auth_anchor=demo_runner::Ms(planned);}
                                        else {render_chapter=sync_label;render_chapter_anchor=demo_runner::Ms(planned);}
                                        sync_label.clear();
                                    }
                                } else if(controller_gate.prompting()) {
                                    if(unattended) {auto_auth_anchor=demo_runner::Ms(planned);pending_chapter.clear();}
                                    else {sync_label="OPERATOR_AUTH";runner.pause_at(key_now,demo_runner::Ms(planned));trace(key_now,"PAUSE_AUTH",sync_label);}
                                }
                            }
                        } else if(next_key=="RESET") {
                            if(!(fixed?script_granted:controller_gate.can_tune(tuning_available))) script_abort("tuning grant required for RESET");
                            else {
                                unsigned reset=0;
                                update_state([&](ClientState &s){reset=s.reset_monitor_overruns(key_now);});
                                if(reset!=3) script_abort("fresh health telemetry required for RESET");
                                else tuning_message="Monitor overrun counters reset for 3/3 services (local measurement).";
                            }
                        } else if(demo_runner::tune_action(next_key,cmd) || demo_runner::background_tune(next_key,cmd)) {
                            const bool background=next_key.rfind("BG:",0)==0;
                            if(!(background?script_granted:controller_gate.can_tune(tuning_available))) script_abort("tuning grant required for SET");
                            else {
                                if(!background) {
                                    controller_diagnostics=0;controller_editing=false;
                                    const auto index=controller_ui::tuning_index(cmd.target,cmd.knob);
                                    if(index<controller_ui::rows().size()) {
                                        controller_selected=index; controller_centered=true;
                                    }
                                }
                                cmd.serial=++controller_serial;script_set=cmd;script_set_deadline=key_now+std::chrono::seconds(30);
                                script_set_label=background?next_key.substr(3):next_key;
                                script_notice="REQUESTED "+script_set_label;tuning_message=script_notice;
                                if(!send_controller_tune(cmd)) script_abort("SET not accepted by local command gate");
                            }
                        } else if(demo_runner::profile_action(next_key,op,profile_name)) {
                            if(!controller_gate.can_tune(tuning_available)) script_abort("tuning grant required for profile");
                            else {
                                controller_diagnostics=0;controller_editing=false;tuning_message.clear();script_notice="REQUESTED "+next_key;
                                script_profile_generation=profiles.persisted_generation();
                                script_profile=profiles.begin_named(op,profile_name,key_now,controller_serial,send_controller_profile);
                                if(!script_profile) script_abort("profile request not accepted");
                            }
                        } else {result=demo_key(next_key,key);}
                    }
                }
            } else if (runner.active() && result!=ERR && !(result==KEY_CODE_YES&&key==KEY_RESIZE)) {
                // Physical interaction pauses the timeline before dispatch.
                if(measurements.active()) {script_abort("measurement interrupted by operator");result=ERR;}
                else if(unattended) {script_abort("operator cancelled automatic demo");result=ERR;}
                else {runner.pause(key_now);sync_label="OPERATOR";hold_active=false;trace(key_now,"PAUSE","physical input");}
                redraw=true;
            }
            // Only D (pause/resume) keeps a conceptual slide visible. Other
            // physical controls return to the ordinary live views.
            if(!injected && !text_entry && result!=ERR && !(result==KEY_CODE_YES&&key==KEY_RESIZE)) {
                slides.clear();
            }
            if (result == KEY_CODE_YES && key == KEY_RESIZE) {
                redraw = true;
            } else if (controller_gate.prompting()) {
                if(auto_auth_pending) {
                    if(result!=ERR){script_abort("automatic authentication cancelled by operator");result=ERR;redraw=true;}
                    else if(key_now>=auto_auth_due){
                        // PBKDF2 runs off the UI/lease renewal thread. It uses
                        // the normal verifier and applies the same Gate outcome.
                        if(!auto_auth_started) {
                            auto_auth_started=controller_gate.start_demo_default(key_now,tuning_available);
                            if(!auto_auth_started)script_abort("automatic demo PIN unavailable");
                        } else {
                            controller_auth::Result decision;
                            if(controller_gate.poll_demo_default(key_now,tuning_available,decision)) {
                                auto_auth_pending=auto_auth_started=false;
                                if(decision!=controller_auth::Result::Success)script_abort("automatic demo PIN rejected; use the documented demo credential or interactive mode");
                                else {controller_editing=false;trace(key_now,"AUTH_CONFIRMED","local demo authentication");
                                    if(unattended) {
                                        // Named audio starts only after successful verification.
                                        // An un-named challenge has no chapter to re-anchor.
                                        if(!pending_chapter.empty()) {
                                            render_chapter=pending_chapter;render_chapter_anchor=auto_auth_anchor;pending_chapter.clear();
                                        }
                                        sync_label.clear();
                                    } else if(sync_label=="OPERATOR_AUTH") {runner.toggle(demo_runner::Clock::now());sync_label.clear();}}
                            } else if(key_now-auto_auth_due>std::chrono::seconds(15))script_abort("automatic demo PIN verification timed out");
                        }
                        redraw=true;
                    }
                } else if (controller_gate.challenge()==controller_auth::Challenge::Tune && !tuning_available) {
                    controller_gate.cancel(); if (runner.state()==demo_runner::Runner::State::Paused) runner.abort();
                    flushinp(); redraw=true; continue;
                }
                const auto auth_now = controller_auth::Clock::now();
                if (result == OK && key == 27) {
                    controller_gate.cancel();
                    if (runner.state()==demo_runner::Runner::State::Paused) {
                        runner.abort(); journey.manual(drive::Mode::Parking);
                        drive_session.select(journey.mode());
                    }
                    flushinp();
                    redraw = true;
                } else if (controller_gate.configured() && !controller_gate.cooling_down(auth_now)) {
                    if (password_enter(result, key)) {
                        const auto decision = controller_gate.submit(auth_now, tuning_available);
                        // Drop queued input from the challenge, not controller shortcuts.
                        flushinp();
                        if (decision == controller_auth::Result::Success) {
                            controller_editing = false;
                        } else if (decision==controller_auth::Result::Unavailable && runner.state()==demo_runner::Runner::State::Paused) runner.abort();
                        redraw = true;
                    } else if (password_edit(controller_gate.input(), result, key)) {
                        redraw = true;
                    }
                }
            } else if (emergency || (injected && !profiles.open() && result==OK && key==L'S')) {
                // Request PARK directly, not the next Halt. A physical emergency
                // also aborts the presentation. Scripted S is a planned reset cue.
                if (!injected && demo_loaded && (runner.active()||runner.state()==demo_runner::Runner::State::Paused)) {runner.abort(); script_set={}; script_profile=false; handoff=false;measurements.cancel(demo_runner::Clock::now());hold_active=false;slides.reset();}
                if (profiles.open()) profiles.cancel();
                journey.manual(drive::Mode::Parking);
                drive_session.select(journey.mode(),true);
                update_state([](ClientState &s){s.emergency_reset_overruns();});
                help_visible=false; redraw=true;
            } else if (profiles.open()) {
                using Mode=controller_ui::Profiles::Mode;
                if(result==OK&&key==27){profiles.cancel();redraw=true;}
                else if(password_enter(result,key)){profiles.confirm(input_now,controller_serial,send_controller_profile);redraw=true;}
                else if(profiles.mode()==Mode::Name){
                    if((result==KEY_CODE_YES&&key==KEY_BACKSPACE)||(result==OK&&(key==127||key==8)))profiles.backspace();
                    else if(result==OK)profiles.append(key);
                    redraw=true;
                }else if(result==KEY_CODE_YES&&(key==KEY_UP||key==KEY_DOWN)){profiles.move(key==KEY_UP?-1:1);redraw=true;}
            } else if (!injected && !help_visible &&
                       mm_client_load::decode_key(result, key) != mm_client_load::Key::None) {
                // Physical-only, independent of the Controller PIN and tuning.
                // PIN/profile dialogs have already consumed their own input.
                using Key = mm_client_load::Key;
                switch (mm_client_load::decode_key(result, key)) {
                case Key::CpuUp: client_load.cpu_step(1); break;
                case Key::CpuDown: client_load.cpu_step(-1); break;
                case Key::RamUp: client_load.ram_step(1); break;
                case Key::RamDown: client_load.ram_step(-1); break;
                default: break;
                }
                redraw = true;
            } else if (result==OK && key==L'?') {
                help_visible=!help_visible; redraw=true;
            } else if ((result==KEY_CODE_YES && (key==KEY_LEFT||key==KEY_RIGHT)) ||
                       (result==OK && (key==L'c'||key==L'C'||key==L's'))) {
                if (drive_ready) {
                    const bool awaiting=drive_session.awaiting_telemetry(session_mode) || before_input.motion.emergency;
                    if (result==KEY_CODE_YES && !awaiting) {
                        if(assist_stop && key==KEY_LEFT) { // locally display the latch; Controller also denies new REV
                            redraw=true;
                        } else {
                            // Manual steps use actual Halt. Existing scripted RIGHT/RIGHT
                            // pairs first acknowledge the completed Reverse, then depart.
                            const auto base=injected && assist_stop && journey.mode()==drive::Mode::Reverse
                                ?drive::Mode::Reverse:actual_mode;
                            journey.manual(drive::step_mode(base,key==KEY_RIGHT));
                            drive_session.select(journey.mode());
                        }
                    } else if (result==OK && (key==L'c'||key==L'C')) {
                        if (!awaiting && actual_mode==drive::Mode::Parking && !journey.automatic()) {
                            journey.manual(drive::Mode::Parking);
                            if (journey.start(key_now)) drive_session.select(journey.mode());
                        }
                    } else if (result==OK && key==L's') {
                        if (journey.automatic() || !awaiting) {
                            if (!journey.automatic()) journey.manual(actual_mode);
                            const auto old=journey.mode();
                            journey.stop(key_now);
                            if (journey.mode()!=old) drive_session.select(journey.mode());
                        }
                    }
                } else {
                    drive_session.fail("OFFLINE");journey.manual(drive::Mode::Parking);
                    if (injected) runner.abort();
                }
                redraw=true;
            } else if (help_visible && !(result==OK && (key==L'q'||key==L'Q')) &&
                       (controller_gate.visible() || (!camera_before_input && !(blocked_before_input&&video_visible)))) {
                if (result==OK && key==27) {help_visible=false;redraw=true;}
            } else if (result == OK && (key == L'q' || key == L'Q')) {
                controller_gate.close();
                running.store(false);
            } else if (result == OK && (key == L'o' || key == L'O')) {
                if (controller_gate.visible()) controller_gate.close();
                else controller_gate.begin_open();
                controller_diagnostics = false;
                controller_editing = false;
                controller_selected = 0; controller_centered=false;
                controller_proposed = 0;
                redraw = true;
            } else if (controller_gate.visible()) {
                controller::Snapshot ctrl;
                { std::lock_guard<std::mutex> lock(controller_mutex); ctrl = controller_state; }
                const auto &items = controller_ui::rows();
                if (result == OK && (key == L'i' || key == L'I')) {
                    controller_diagnostics=(controller_diagnostics+1)%3;
                    controller_editing=false; controller_proposed=0; redraw=true;
                } else if (controller_gate.can_tune(tuning_available) && result==OK && (key==L'r'||key==L'R')) {
                    unsigned reset=0;
                    update_state([&](ClientState &s){ reset=s.reset_monitor_overruns(input_now); });
                    tuning_message="Monitor overrun counters reset for "+std::to_string(reset)+"/3 services (local measurement).";
                    controller_editing=false; controller_proposed=0; redraw=true;
                } else if (controller_gate.can_tune(tuning_available) && result==OK && (key==L'u'||key==L'U')) {
                    controller_editing=false; controller_proposed=0;
                    if (command_pending || ctrl.auto_pending) tuning_message="Wait for CPU SET confirmation before switching automatic load.";
                    else if (ctrl.auto_enabled>1) tuning_message="Automatic load switch unavailable; update Controller.";
                    else {
                        tuning_message.clear();
                        send_controller_tune({++controller_serial,controller::Target::Controller,
                            controller::Knob::AutoLoad,1u-ctrl.auto_enabled,controller::Status::Pending});
                    }
                    redraw=true;
                } else if (controller_diagnostics) {
                    if (result == OK && key == 27) { controller_diagnostics=false; redraw=true; }
                } else if (result == OK && (key == L't' || key == L'T')) {
                    if (injected&&!tuning_available) runner.abort();
                    controller_gate.begin_tune(tuning_available);
                    controller_editing = false; controller_proposed = 0; redraw = true;
                } else if (controller_gate.can_tune(tuning_available) && result==OK && (key==L'w'||key==L'W'||key==L'l'||key==L'L')) {
                    controller_editing=false; controller_proposed=0;
                    if (command_pending) tuning_message="Wait for SET confirmation before saving or loading.";
                    else {
                        tuning_message.clear();
                        if(key==L'w'||key==L'W') profiles.begin_save();
                        else profiles.begin_load(input_now,controller_serial,send_controller_profile);
                    }
                    redraw=true;
                } else if (!controller_diagnostics && result==KEY_CODE_YES &&
                           (key==KEY_PPAGE || key==KEY_NPAGE)) {
                    const controller_ui::TuningPage page(getmaxy(stdscr),controller_selected);
                    controller_selected=page.turn(key==KEY_NPAGE ? 1 : -1);
                    controller_centered=false; controller_editing=false; controller_proposed=0; redraw=true;
                } else if ((result == KEY_CODE_YES && key == KEY_UP) ||
                           (result == OK && key == L'k')) {
                    controller_centered=false;
                    if (controller_selected) --controller_selected;
                    controller_editing = false; redraw = true;
                } else if ((result == KEY_CODE_YES && key == KEY_DOWN) ||
                           (result == OK && key == L'j')) {
                    controller_centered=false;
                    controller_selected = std::min(items.size() - 1, controller_selected + 1);
                    controller_editing = false; redraw = true;
                } else if (result == OK && key == 27) {
                    if (controller_editing) controller_editing = false;
                    else {
                        controller_gate.close();
                        controller_diagnostics = false;
                        controller_selected = 0; controller_centered=false;
                    }
                    controller_proposed = 0;
                    redraw = true;
                } else if (result == OK && controller_gate.can_tune(tuning_available) &&
                        (key == L'+' || key == L'-')) {
                    const auto row = items[controller_selected];
                    if (!controller_editing) {
                        const auto &node = ctrl.nodes[static_cast<unsigned>(row.target)];
                        if (node.statuses[controller::index(row.knob)] != controller::Status::Ok ||
                            node.values[controller::index(row.knob)] == 0xffffffffu) {
                            // Unknown resource values must not be converted into an
                            // accidental unsafe initial limit (e.g. QM 20%).
                            redraw = true;
                            continue;
                        }
                        controller_proposed = controller_ui::current(ctrl, row);
                        controller_editing = true;
                    }
                    controller_proposed = controller_ui::adjust(row, controller_proposed,
                                                            key == L'+' ? 1 : -1,
                                                            ctrl.nodes[static_cast<unsigned>(row.target)].parent_mask,
                                                            ctrl.nodes[static_cast<unsigned>(row.target)].cpu.period_ms);
                    redraw = true;
                } else if (controller_gate.can_tune(tuning_available) && controller_editing &&
                           password_enter(result, key)) {
                    const auto row = items[controller_selected];
                    controller::Command cmd;
                    cmd.serial = ++controller_serial;
                    cmd.target = row.target;
                    cmd.knob = row.knob;
                    cmd.value = controller_proposed;
                    cmd.status = controller::Status::Pending;
                    if (command_pending) tuning_message="Wait for SET confirmation.";
                    else if (controller::valid(cmd) && controller_tuning_available()) {
                        tuning_message.clear(); send_controller_tune(cmd);
                    }
                    controller_editing = false; redraw = true;
                }
            } else if (camera_before_input) {
                // The automatic camera is not dismissible with X/ESC. Only
                // explicitly changing the monitor/video visibility can hide it.
                if (result == OK && (key == L'm' || key == L'M')) {
                    monitor_visible = !monitor_visible;
                    redraw = true;
                } else if (result == OK && (key == L'v' || key == L'V')) {
                    if (video_visible) {
                        video.stop();
                        video_visible = false;
                    } else {
                        video.browse();
                        video_visible = true;
                    }
                    redraw = true;
                }
            } else if (blocked_before_input && video_visible) {
                // Fast warning is a non-dismissible video safety interlock.
                // X/V closes the video intent; it cannot start playback.
                if (result == OK && (key == L'v' || key == L'V' ||
                                     key == L'x' || key == L'X' || key == 27)) {
                    video.stop();
                    video_visible = false;
                    redraw = true;
                } else if (result == OK && (key == L'm' || key == L'M')) {
                    monitor_visible = !monitor_visible;
                    redraw = true;
                }
            } else if (video_visible) {
                if (result == OK && (key == L'v' || key == L'V')) {
                    video.stop();
                    video_visible = false;
                    redraw = true;
                } else if (result == OK && (key == L'x' || key == L'X' || key == 27)) {
                    if (video.playing())
                        video.stop();
                    else
                        video_visible = false;
                    redraw = true;
                } else if (!video.playing()) {
                    if (result == KEY_CODE_YES && key == KEY_UP) {
                        video.move(-1); redraw = true;
                    } else if (result == KEY_CODE_YES && key == KEY_DOWN) {
                        video.move(1); redraw = true;
                    } else if (result == KEY_CODE_YES && key == KEY_PPAGE) {
                        video.page(-10); redraw = true;
                    } else if (result == KEY_CODE_YES && key == KEY_NPAGE) {
                        video.page(10); redraw = true;
                    } else if ((result == KEY_CODE_YES && key == KEY_ENTER) ||
                               (result == OK && (key == L'\n' || key == L'\r'))) {
                        video.select(std::chrono::steady_clock::now());
                        redraw = true;
                    } else if (result == OK && (key == L'r' || key == L'R')) {
                        video.browse(); redraw = true;
                    }
                }
            } else if (result == OK) {
                if (key == L'v' || key == L'V') {
                    video.browse();
                    video_visible = true;
                } else {
                    handle_key(key, monitor_visible, off_requested);
                }
                redraw = true;
            }

            if (injected && controller_gate.prompting() && !unattended) runner.pause(key_now);
            // Do not complete a script at the instant its last key is emitted:
            // first allow the mode request / profile operation to finish.
            if (!injected && !script_set.serial && !script_profile && !drive_session.awaiting_telemetry(session_mode) &&
                       (actual_mode!=drive::Mode::Halt || before_input.motion.stopped) && !command_pending && !profiles.open() &&
                !controller_gate.prompting()&&render_chapter.empty()&&!slides.loading()&&!measurements.active()) redraw|=runner.finish();
            if(handoff && runner.state()==demo_runner::Runner::State::Done && presentation_main) {
                if(drive_ready && actual_mode==drive::Mode::Parking && before_input.motion.stopped) {
                    exit_status=42;running.store(false);
                } else script_abort("Park not confirmed at host handoff");
            }
            // Dispatch a fresh request after input without waiting for another UI tick.
            if (drive_session.tick(std::chrono::steady_clock::now(),
                                   drive_online&&(drive_ready||drive_session.parking_requested()),outgoing)) send_drive(outgoing);
            const bool paused=runner.state()==demo_runner::Runner::State::Paused;
            std::string sync_notice;
            if(paused) {
                const auto label=sync_label.empty()?std::string("OPERATOR"):sync_label;
                if(label=="ROOT_HANDOFF") sync_notice="SYNC ROOT_HANDOFF | Audio OFF; D opens Root list";
                else if(label.rfind("LATE ",0)==0) sync_notice="SYNC "+label+(automatic?" | D resume or A abort":" | Align CURRENT clip; D resume or A abort");
                else if(label=="OPERATOR"||label=="OPERATOR_AUTH"||label=="MANUAL")
                    sync_notice="SYNC "+label+(controller_gate.prompting()?" | Authentication pending; D + CURRENT clip after confirmation":" | D + CURRENT clip");
                else sync_notice="SYNC "+label+(controller_gate.prompting()?" | Automatic PIN; after confirmation D + audio ":" | D + audio ")+label;
            }
            const std::string demo_label=(auto_auth_pending && unattended ? "DEMO:WAIT AUTH" : presentation_drive && runner.state()==demo_runner::Runner::State::Done ?
                "FAULT:DRIVING (QM stop pending)" : runner.status_label())+(paused&&!sync_label.empty()?" "+sync_label:"")+(script_error.empty()?"":" "+script_error)+
                (handoff && runner.state()==demo_runner::Runner::State::Done && !presentation_main?" (Root tail not run)":"");
            const std::string drive_warning=!drive_session.error().empty()?"DRV:"+drive_session.error():
                !drive_ready?"DRV:OFFLINE":drive_session.ack_late(std::chrono::steady_clock::now())?"DRV:ACK WAIT":"";
            redraw|=terminal.set_demo_status(input_status.label(journey),demo_label,drive_warning);
            redraw|=terminal.set_parking_state(pa_state);
            redraw|=terminal.set_presentation_notice(paused?sync_notice:
                presentation_drive && runner.state()==demo_runner::Runner::State::Done?
                "FAULT TEST: automatic QM stop pending; any key cancels":script_notice);

            redraw |= terminal.set_client_load(client_load.snapshot(), client_cpu.sample());

            // Continue receiving and aging telemetry while the video overlay
            // is visible. No video operation sends radio control messages.
            ClientState snapshot;
            {
                std::lock_guard<std::mutex> lock(state_mutex);
                const auto now = std::chrono::steady_clock::now();
                state.refresh_radio_health(now);
                state.refresh_engine_health(now);
                state.refresh_sensors_health(now);
                state.refresh_engine_mode(now);
                snapshot = state;
            }
            sensors::ClientView sensor_snapshot;
            {
                std::lock_guard<std::mutex> lock(sensors_mutex);
                sensor_snapshot = sensor_view;
            }
            const auto now = std::chrono::steady_clock::now();
            const bool camera_visible = sensors::show_reverse_camera(
                    snapshot.reversing_now(now)||sensor_snapshot.camera_state(now)==sensors::CameraState::Active||
                    pa_state==parking::State::Blocked,
                    monitor_visible || slides.visible(), video_visible);
            const bool fast_warning = snapshot.video_blocked() && video_visible;
            const bool controller_overlay = controller_gate.visible() || controller_gate.prompting();
            const bool show_help=help_visible&&!controller_gate.prompting()&&!profiles.open()&&
                (controller_gate.visible()||(!camera_visible&&!fast_warning));
            // Live camera / Fast warning / authentication always outrank a slide.
            const bool slide_visible=slides.visible()&&!camera_visible&&!fast_warning&&!controller_overlay;
            const bool overlay_visible = camera_visible || fast_warning || controller_overlay || show_help || slide_visible;
            if (overlay_visible != overlay_was_visible) {
                if (overlay_visible)
                    video.pause(now);
                else
                    video.resume(now);
                overlay_was_visible = overlay_visible;
                redraw = true;
            }
            // Video is driven by the server's leased playback state.
            // Only the independently rendered rear camera needs this scalar lease.
            const bool moving_media = !controller_overlay && camera_visible &&
                    sensor_snapshot.fresh_frame(now) != nullptr;
            if (snapshot.radio.availability == Availability::Available &&
                (moving_media != last_media_active ||
                 now - last_media_report >= std::chrono::seconds(1))) {
                app->send(new_request(RADIO_SET_CAMERA_ACTIVE_METHOD_ID,moving_media?1:0));
                last_media_active=moving_media; last_media_report=now;
            }
            if (video_visible)
                redraw |= video.poll(now,snapshot.radio.availability==Availability::Available);
            bool dirty;
            { std::lock_guard<std::mutex> lock(controller_mutex); dirty=controller_changes.dirty(); }
            redraw |= terminal.set_controller_indicator(controller_gate.indicator(dirty));
            const std::string visible=controller_gate.prompting()?"AUTH":show_help?"HELP":
                controller_gate.visible()?(profiles.open()?"PROFILES":controller_diagnostics==2?"MUTEX":controller_diagnostics==1?"CPU":"RESOURCE"):
                fast_warning?"FAST_WARNING":camera_visible?"CAMERA":slide_visible?(slides.frame()?"SLIDE:"+slides.name():"SLIDE_PENDING"):
                video_visible?(video.playing()?"VIDEO_FRAME":"VIDEO_CATALOG"):monitor_visible?"MONITOR":"RADIO";
            int terminal_rows, terminal_cols;getmaxyx(stdscr,terminal_rows,terminal_cols);
            const bool slide_fits=!slide_visible||!slides.frame()||(terminal_cols>=slides.frame()->max_width&&terminal_rows>=slides.frame()->max_height+2);
            const std::string actual_view=(terminal_rows<24 || terminal_cols<90||!slide_fits)?"SMALL_TERMINAL":visible;
            redraw|=actual_view!=rendered_view;
            if (controller_gate.prompting()) {
                if (redraw || now - last_rendered >= std::chrono::seconds(1)) {
                    const bool cooling = controller_gate.cooling_down(now);
                    const bool configured = controller_gate.configured();
                    std::string message;
                    if (!configured) message = "Not configured: run multimedia-client --set-controller-password";
                    else if (cooling) message = "Access denied. Retry in " +
                        std::to_string(controller_gate.retry_seconds(now)) + "s";
                    else if (controller_gate.input().invalid()) message = "Invalid/too long input; clear and try again";
                    else if (controller_gate.failed()) message = "Access denied. Try again";
                    else if(auto_auth_pending)message="Demo: verifying default PIN automatically";
                    else message = controller_gate.challenge()==controller_auth::Challenge::Tune ?
                        "Confirm PIN / password to unlock tuning" : "Enter your controller PIN / password";
                    terminal.render_password(controller_gate.challenge()==controller_auth::Challenge::Tune ?
                        "CONTROLLER TUNING ACCESS" : "CONTROLLER ACCESS",
                        controller_gate.input(), message, configured && !cooling);
                    last_rendered = now; redraw = false;
                }
            } else if (show_help) {
                if (redraw || now-last_rendered>=std::chrono::seconds(1)) {
                    terminal.render_help(); last_rendered=now; redraw=false;
                }
            } else if (controller_gate.visible()) {
                controller::Snapshot ctrl;
                bool online, fresh;
                {
                    std::lock_guard<std::mutex> lock(controller_mutex);
                    ctrl = controller_state;
                    online = controller_online;
                    fresh = controller_seen &&
                        now - controller_received_at <= std::chrono::seconds(4);
                }
                demo_profiles::Packet profile_reply; bool reply_seen=false;
                {
                    std::lock_guard<std::mutex> lock(controller_mutex);
                    if(controller_profile_seen){profile_reply=controller_profile_reply;controller_profile_seen=false;reply_seen=true;}
                }
                if(!controller_gate.can_tune(online&&fresh&&ctrl.tuning_enabled)) profiles.unavailable();
                else if(profiles.open()) {
                    if(reply_seen) redraw|=profiles.receive(profile_reply,demo_profiles::active(),ctrl,now,controller_serial,send_controller_tune);
                    redraw|=profiles.tick(ctrl,now,controller_serial,send_controller_tune);
                }
                if (profiles.persisted_generation()!=persisted_generation) {
                    persisted_generation=profiles.persisted_generation();
                    std::lock_guard<std::mutex> lock(controller_mutex);
                    controller_changes.persisted(); redraw=true;
                }
                if(profiles.open()) {
                    if(redraw||now-last_rendered>=std::chrono::seconds(1)){
                        terminal.render_profiles(profiles);last_rendered=now;redraw=false;
                    }
                } else if (redraw || now - last_rendered >= std::chrono::seconds(1) ||
                    ctrl.sequence != controller_rendered_sequence) {
                    terminal.render_controller(ctrl, online, fresh,
                        controller_gate.can_tune(online && fresh && ctrl.tuning_enabled), controller_selected, controller_centered,
                        controller_editing, controller_proposed,controller_diagnostics,
                        paused?sync_notice:(tuning_message.empty()?profiles.message():tuning_message));
                    controller_rendered_sequence = ctrl.sequence;
                    last_rendered = now; redraw = false;
                }
            } else if (fast_warning) {
                if (redraw || snapshot.generation != rendered_generation) {
                    rendered_generation = snapshot.generation;
                    terminal.render_fast_warning(snapshot, monitor_visible);
                    redraw = false;
                }
            } else if (camera_visible) {
                if (redraw || sensor_snapshot.generation() != rendered_sensor_generation ||
                    now - last_rendered >= std::chrono::milliseconds(250)) {
                    terminal.render_camera(sensor_snapshot, now, snapshot,
                                           monitor_visible);
                    rendered_sensor_generation = sensor_snapshot.generation();
                    last_rendered = now;
                    redraw = false;
                }
            } else if (slide_visible) {
                if(redraw || now-last_rendered>=std::chrono::seconds(1)) {
                    const bool rendered=terminal.render_static_frame(slides.frame(),slides.name(),snapshot);
                    last_rendered=now;redraw=slides.frame() && slide_fits && !rendered;
                }
            } else if (video_visible) {
                if (redraw || snapshot.generation != rendered_generation) {
                    rendered_generation = snapshot.generation;
                    terminal.render_video(video, snapshot);
                    redraw = false;
                }
            } else if (redraw || snapshot.generation != rendered_generation ||
                       (monitor_visible && now - last_rendered >= std::chrono::seconds(1))) {
                // Read the current Controller snapshot for QM resource access,
                // independent of interactive Controller authentication.
                controller::Snapshot monitor_ctrl; bool monitor_ctrl_fresh;
                {std::lock_guard<std::mutex> lock(controller_mutex);
                    monitor_ctrl=controller_state;monitor_ctrl_fresh=controller_online && controller_seen && now-controller_received_at<=std::chrono::seconds(4);}
                terminal.render(snapshot, monitor_visible, sensor_snapshot,monitor_ctrl,monitor_ctrl_fresh);
                rendered_generation = snapshot.generation;
                last_rendered = now;
                redraw = false;
            }
            if(actual_view!=rendered_view && !redraw) {
                rendered_view=actual_view;
                if(demo_loaded && (runner.active()||runner.state()==demo_runner::Runner::State::Paused)) trace(now,"VIEW_RENDER",rendered_view);
            }
            if(unattended && runner.active() && !render_chapter.empty()) {
                // The chapter is a machine event, not an operator gate. Fail
                // closed rather than narrating an absent/obscured display.
                bool expected=!redraw && actual_view!="SMALL_TERMINAL" && actual_view!="AUTH" && actual_view!="SLIDE_PENDING";
                if(render_chapter=="CONTROLLER_PIN") expected=expected && actual_view=="CPU";
                if(render_chapter=="TUNING_PIN" || render_chapter=="PROFILES") expected=expected && actual_view=="RESOURCE";
                if(render_chapter=="TUNING_PIN") expected=expected && controller_gate.can_tune(tuning_available);
                if(render_chapter=="ROOT_HANDOFF") expected=expected && drive_ready && actual_mode==drive::Mode::Parking && before_input.motion.stopped;
                if(render_chapter=="CPU") expected=expected && actual_view=="SLIDE:cpu";
                if(render_chapter=="DEPLOYMENT") expected=expected && actual_view=="SLIDE:deployment";
                if(expected) {
                    const auto confirmed=demo_runner::Clock::now();
                    const bool continuous=presentation_main && chapter_fd<0 &&
                        (demo_name=="presentation.demo" || demo_name=="presentation.md");
                    // v2-03 continuous playback starts during launcher startup.
                    // Absorb the measured lead in the initial stationary interval.
                    if(continuous && render_chapter=="CLIENT_START")
                        runner.chapter(confirmed,demo_runner::Ms(1800));
                    else runner.chapter(confirmed,render_chapter_anchor,continuous);
                    trace(confirmed,"CHAPTER_READY",render_chapter);render_chapter.clear();
                } else if(runner.elapsed(now)-render_chapter_anchor>std::chrono::seconds(20))
                    script_abort("chapter display unavailable: "+render_chapter);
            }
        }

        // Release all deliberate load before disconnecting. An OOM SIGKILL
        // cannot execute this path; the kernel reclaims the process mappings.
        client_load.stop();
        // Best-effort Park on normal exit; Engine's bounded lease covers a
        // lost client/Controller or an outstanding mode request.
        journey.manual(drive::Mode::Parking); drive_session.select(journey.mode());
        drive::Command park;
        if (drive_session.tick(std::chrono::steady_clock::now(),true,park)) send_drive(park);
        // Release playback and the rear-camera lease before disconnecting.
        video.stop();
        if (last_media_active)
            app->send(new_request(RADIO_SET_CAMERA_ACTIVE_METHOD_ID, 0));
        app->stop();
        vsomeip_thread.join();
        app->clear_all_handler();
        app->unsubscribe(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_VIDEO_EVENTGROUP_ID);
        app->release_event(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_VIDEO_FRAME_EVENT_ID);
        app->unsubscribe(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_HEALTH_EVENTGROUP_ID);
        app->unsubscribe(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_EVENTGROUP_ID);
        app->release_event(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, RADIO_HEALTH_EVENT_ID);
        for (vsomeip::event_t id : {RADIO_VOLUME_EVENT_ID, RADIO_STATION_EVENT_ID,
                                    RADIO_SONG_EVENT_ID, RADIO_ARTIST_EVENT_ID})
            app->release_event(RADIO_SERVICE_ID, RADIO_INSTANCE_ID, id);
        app->release_service(RADIO_SERVICE_ID, RADIO_INSTANCE_ID);
        app->unsubscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_HEALTH_EVENTGROUP_ID);
        app->unsubscribe(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENTGROUP_ID);
        app->release_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_MOTION_EVENT_ID);
        app->release_event(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID, ENGINE_HEALTH_EVENT_ID);
        app->release_service(ENGINE_SERVICE_ID, ENGINE_INSTANCE_ID);
        for (auto group : {SENSORS_CAMERA_EVENTGROUP_ID, SENSORS_ULTRASONIC_EVENTGROUP_ID,
                           SENSORS_CAMERA_STATUS_EVENTGROUP_ID, SENSORS_HEALTH_EVENTGROUP_ID})
            app->unsubscribe(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID, group);
        for (auto event : {SENSORS_CAMERA_FRAME_EVENT_ID, SENSORS_ULTRASONIC_EVENT_ID,
                           SENSORS_CAMERA_STATUS_EVENT_ID, SENSORS_HEALTH_EVENT_ID})
            app->release_event(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID, event);
        app->release_service(SENSORS_SERVICE_ID, SENSORS_INSTANCE_ID);
        app->unsubscribe(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                         CONTROLLER_EVENTGROUP_ID);
        app->release_event(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID,
                           CONTROLLER_STATUS_EVENT_ID);
        app->release_service(CONTROLLER_SERVICE_ID, CONTROLLER_INSTANCE_ID);

    } // Restore the terminal before the original DLT shutdown workaround.
    if(!exit_reason.empty()) std::cerr<<exit_reason<<'\n';
    std::fflush(nullptr);
    if(chapter_fd>=0) close(chapter_fd);
    _exit(exit_status);
}
