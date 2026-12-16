#pragma once

#include <chrono>
#include <climits>
#include <cstdint>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

#include "demo-health.hpp"
#include "demo-modes.hpp"
#include "drive-protocol.hpp"

// Independent of vsomeip and ncurses so the state model can be tested alone.
namespace mm_ui {

enum class Availability { Unknown, Available, Unavailable };
enum class Communication { Unknown, Receiving, Unavailable, Stale };
enum class ServiceKind { Radio, Engine, Sensors };
enum class Health { Unknown, Normal, Degraded, Failed };
enum class Evidence { None, DemoIndicator, Telemetry };
enum class Direction { Unknown, Slow, Reverse, Fast, Parking, Halt };
enum class TextColor { Default, Red, Yellow, Magenta };

inline Health health_from_wire(demo_health::Level value) {
    switch (value) {
    case demo_health::Level::Normal: return Health::Normal;
    case demo_health::Level::Degraded: return Health::Degraded;
    case demo_health::Level::Failed: return Health::Failed;
    case demo_health::Level::Unknown: return Health::Unknown;
    }
    return Health::Unknown;
}

struct CpuMetrics {
    bool available = false;
    double cpu_share_percent = 0.0;
    double wall_ms = 0.0;
    double off_cpu_ms = 0.0;
    double deadline_overrun_ms = 0.0;
    unsigned deadline_misses = 0;
};

struct RamMetrics {
    bool available = false;
    std::uint64_t requested_bytes = 0;
    std::uint64_t allocated_bytes = 0;
    unsigned allocation_failures = 0;
};

struct HealthAxis {
    Health state = Health::Unknown;
    Evidence source = Evidence::None;
};

// Source counters remain cumulative. A local reset establishes the reference
// point for the current radio-client measurement, not a remote SET.
struct OverrunCounter {
    bool seen=false;
    std::uint32_t total=0, baseline=0, sequence=0;
    void observe(std::uint32_t value, std::uint32_t seq) {
        // A provider restart (or counter wrap) starts a new source epoch.
        if (seen && (value<total || seq<sequence)) baseline=0;
        seen=true; total=value; sequence=seq;
    }
    void reset() { if (seen) baseline=total; }
    std::uint32_t value() const { return total-baseline; }
};

struct ServiceStatus {
    Availability availability = Availability::Unknown;
    Communication communication = Communication::Unknown;
    HealthAxis cpu;
    HealthAxis ram;
    CpuMetrics cpu_metrics;
    RamMetrics ram_metrics;
    OverrunCounter overruns;
    bool has_message = false;
    std::chrono::steady_clock::time_point last_message{};

    void observe_message() {
        has_message = true;
        if (availability != Availability::Unavailable)
            communication = Communication::Receiving;
        last_message = std::chrono::steady_clock::now();
    }

    void on_availability(bool available) {
        const Availability next = available ? Availability::Available : Availability::Unavailable;
        if (availability != next &&
            (!available || availability == Availability::Unavailable)) {
            // Old telemetry is not evidence of the health of a new session.
            // Preserve initial field notifications received before discovery.
            cpu = HealthAxis{};
            ram = HealthAxis{};
            cpu_metrics = CpuMetrics{};
            ram_metrics = RamMetrics{};
            has_message = false;
            communication = available ? Communication::Unknown : Communication::Unavailable;
        }
        availability = next;
    }

    // Reserved for a future explicit SOME/IP health event from either service.
    void update_cpu(Health value, const CpuMetrics &metrics) {
        cpu = {value, Evidence::Telemetry};
        cpu_metrics = metrics;
        observe_message();
    }

    void update_ram(Health value, const RamMetrics &metrics) {
        ram = {value, Evidence::Telemetry};
        ram_metrics = metrics;
        observe_message();
    }
};

struct StyledGlyph {
    wchar_t value = L'?';
    TextColor color = TextColor::Default;
};

struct StyledText {
    std::vector<StyledGlyph> glyphs;
    unsigned colored_symbols = 0;
};

// Only interpret the SGR sequences emitted by the demo. All other escape
// sequences and terminal control characters are discarded, never executed.
inline StyledText parse_styled_text(const std::string &input) {
    StyledText result;
    TextColor color = TextColor::Default;
    for (std::size_t i = 0; i < input.size();) {
        if (input[i] == '\x1b') {
            if (input.compare(i, 4, "\x1b[0m") == 0) {
                color = TextColor::Default;
                i += 4;
                continue;
            }
            if (input.compare(i, 7, "\x1b[1;31m") == 0) {
                color = TextColor::Red;
                i += 7;
                continue;
            }
            if (input.compare(i, 7, "\x1b[1;33m") == 0) {
                color = TextColor::Yellow;
                i += 7;
                continue;
            }
            if (input.compare(i, 7, "\x1b[1;35m") == 0) {
                color = TextColor::Magenta;
                i += 7;
                continue;
            }
            // Remove unsupported CSI sequences entirely.
            ++i;
            if (i < input.size() && input[i] == '[') {
                ++i;
                for (unsigned length = 0; i < input.size() && length < 32; ++length) {
                    const unsigned char byte = static_cast<unsigned char>(input[i++]);
                    if (byte >= 0x40 && byte <= 0x7e)
                        break;
                }
            }
            color = TextColor::Default;
            continue;
        }

        const unsigned char byte = static_cast<unsigned char>(input[i]);
        if (byte < 0x20 || byte == 0x7f) {
            ++i;
            continue;
        }

        wchar_t glyph = L'?';
        std::mbstate_t state{};
        const std::size_t length = std::mbrtowc(&glyph, input.data() + i,
                                                  input.size() - i, &state);
        if (length == static_cast<std::size_t>(-1) ||
            length == static_cast<std::size_t>(-2) || length == 0) {
            // Skip one invalid byte, but keep the rest of a valid UTF-8 string.
            ++i;
            glyph = L'?';
        } else {
            i += length;
        }
        result.glyphs.push_back({glyph, color});
        if (color != TextColor::Default)
            ++result.colored_symbols;
    }
    return result;
}

struct ClientState {
    ServiceStatus radio;
    ServiceStatus engine;
    ServiceStatus sensors;
    Direction direction = Direction::Unknown;
    Direction last_known_direction = Direction::Unknown;
    bool mode_field_seen = false;
    bool mode_stale = false;
    std::chrono::steady_clock::time_point mode_received_at{};
    drive::Motion motion;
    bool motion_seen = false;
    std::chrono::steady_clock::time_point motion_at{};
    bool parking_hold_seen = false;
    bool parking_hold_enabled = false;

    std::string station;
    std::string title;
    std::string artist;
    std::string last_good_station;
    std::string last_good_title;
    std::string last_good_artist;
    bool station_received = false;
    bool title_received = false;
    bool artist_received = false;
    bool volume_received = false;
    std::uint32_t volume = 0;
    bool ram_warning = false;
    bool ram_warning_from_station = false;
    unsigned demo_colored_symbols = 0;
    bool title_colored = false;
    bool artist_colored = false;
    std::uint64_t generation = 0;
    bool radio_health_seen = false;
    std::chrono::steady_clock::time_point radio_health_at{};
    std::uint32_t radio_health_sequence = 0;
    bool engine_health_seen = false;
    std::chrono::steady_clock::time_point engine_health_at{};
    std::uint32_t engine_health_sequence = 0;
    bool sensors_health_seen = false;
    std::chrono::steady_clock::time_point sensors_health_at{};
    std::uint32_t sensors_health_sequence = 0;

    void radio_health_event(const demo_health::Message &message) {
        if (radio.availability == Availability::Unavailable)
            return;
        apply_health(radio, message);
        radio_health_at = std::chrono::steady_clock::now();
        radio_health_seen = true;
        radio_health_sequence = message.sequence;
        // An explicit recovered RAM state supersedes an old station marker.
        // The marker is only a fallback when no valid RAM state is available.
        ram_warning = radio.ram.state == Health::Failed ||
                (radio.ram.state == Health::Unknown && ram_warning_from_station);
        ++generation;
    }

    void engine_health_event(const demo_health::Message &message) {
        if (engine.availability == Availability::Unavailable)
            return;
        apply_health(engine, message);
        engine_health_at = std::chrono::steady_clock::now();
        engine_health_seen = true;
        engine_health_sequence = message.sequence;
        ++generation;
    }

    void sensors_health_event(const demo_health::Message &message) {
        if (sensors.availability == Availability::Unavailable)
            return;
        apply_health(sensors, message);
        sensors_health_at = std::chrono::steady_clock::now();
        sensors_health_seen = true;
        sensors_health_sequence = message.sequence;
        ++generation;
    }

    // Other sensor events are useful for detecting the data link, even when
    // camera/ultrasonic frames are not currently shown on screen.
    void sensor_message_event() {
        if (sensors.availability == Availability::Unavailable)
            return;
        if (sensors.communication == Communication::Stale) {
            // Frame/status traffic does not make a missing diagnostic
            // heartbeat fresh again. Keep the link timestamp, not its grade.
            sensors.last_message = std::chrono::steady_clock::now();
            sensors.has_message = true;
        } else {
            sensors.observe_message();
        }
    }

    void sensor_availability(bool online) {
        sensors.on_availability(online);
        if (!online) {
            sensors_health_seen = false;
            sensors_health_sequence = 0;
        }
        ++generation;
    }

    void refresh_sensors_health(std::chrono::steady_clock::time_point now) {
        if (!sensors_health_seen || sensors.availability != Availability::Available)
            return;
        if (now - sensors_health_at > std::chrono::seconds(4) &&
            sensors.communication != Communication::Stale) {
            sensors.communication = Communication::Stale;
            sensors.cpu = HealthAxis{};
            sensors.ram = HealthAxis{};
            sensors.cpu_metrics = CpuMetrics{};
            sensors.ram_metrics = RamMetrics{};
            ++generation;
        }
    }

    void refresh_radio_health(std::chrono::steady_clock::time_point now) {
        if (!radio_health_seen || radio.availability != Availability::Available)
            return;
        if (now - radio_health_at > std::chrono::seconds(4) &&
            (radio.cpu.source == Evidence::Telemetry ||
             radio.ram.source == Evidence::Telemetry)) {
            // Metadata may continue to arrive while the health heartbeat is
            // missing. Retire old measurements rather than showing them as live.
            radio.communication = Communication::Stale;
            radio.cpu = HealthAxis{};
            radio.ram = HealthAxis{};
            radio.cpu_metrics = CpuMetrics{};
            radio.ram_metrics = RamMetrics{};
            if (station_received) {
                radio.ram = {ram_warning_from_station ? Health::Failed : Health::Normal,
                             Evidence::DemoIndicator};
            }
            ram_warning = ram_warning_from_station;
            refresh_cpu_demo_indicator();
            ++generation;
        }
    }

    void refresh_engine_health(std::chrono::steady_clock::time_point now) {
        // The engine heartbeat is expected once a second. Do not display
        // old health values as live telemetry after communication stalls.
        if (!engine_health_seen || engine.availability != Availability::Available)
            return;
        if (now - engine_health_at > std::chrono::seconds(4) &&
            engine.communication != Communication::Stale) {
            engine.communication = Communication::Stale;
            engine.cpu = HealthAxis{};
            engine.ram = HealthAxis{};
            engine.cpu_metrics = CpuMetrics{};
            engine.ram_metrics = RamMetrics{};
            ++generation;
        }
    }

    // Emergency stop starts a new local measurement for every known source,
    // including temporarily stale sources. Never modify provider counters.
    void emergency_reset_overruns() {
        radio.overruns.reset(); engine.overruns.reset(); sensors.overruns.reset();
        ++generation;
    }

    unsigned reset_monitor_overruns(std::chrono::steady_clock::time_point now) {
        unsigned reset=0;
        auto one=[&](ServiceStatus &service, bool seen, std::chrono::steady_clock::time_point at) {
            if (seen && now-at<=std::chrono::seconds(4) &&
                service.availability==Availability::Available && service.cpu_metrics.available &&
                service.overruns.seen) { service.overruns.reset(); ++reset; }
        };
        one(radio,radio_health_seen,radio_health_at);
        one(engine,engine_health_seen,engine_health_at);
        one(sensors,sensors_health_seen,sensors_health_at);
        ++generation; return reset;
    }

    void cpu_health_event(ServiceKind service, Health value, const CpuMetrics &metrics) {
        (service == ServiceKind::Radio ? radio :
            service == ServiceKind::Engine ? engine : sensors).update_cpu(value, metrics);
        ++generation;
    }

    void ram_health_event(ServiceKind service, Health value, const RamMetrics &metrics) {
        (service == ServiceKind::Radio ? radio :
            service == ServiceKind::Engine ? engine : sensors).update_ram(value, metrics);
        ++generation;
    }

    std::uint64_t radio_session = 0;
    void radio_availability(bool online) {
        if (online && radio.availability != Availability::Available) ++radio_session;
        radio.on_availability(online);
        if (!online) {
            ram_warning = false;
            ram_warning_from_station = false;
            radio_health_seen = false;
            station_received = title_received = artist_received = volume_received = false;
            title_colored = artist_colored = false;
            demo_colored_symbols = 0;
            station.clear();
            title.clear();
            artist.clear();
        }
        ++generation;
    }

    void engine_availability(bool online) {
        engine.on_availability(online);
        if (!online) {
            direction = Direction::Unknown;
            mode_field_seen = false;
            motion_seen = false;
            mode_stale = false;
            parking_hold_seen = false;
            parking_hold_enabled = false;
            engine_health_seen = false;
        }
        ++generation;
    }

    void station_event(const std::string &value, const std::string &ram_marker) {
        if (radio.availability == Availability::Unavailable)
            return;
        station = value;
        station_received = true;
        radio.observe_message();
        ram_warning_from_station = value == ram_marker;
        if (ram_warning_from_station) {
            if (radio.ram.source != Evidence::Telemetry)
                radio.ram = {Health::Failed, Evidence::DemoIndicator};
        } else {
            last_good_station = value;
            if (radio.ram.source != Evidence::Telemetry)
                radio.ram = {Health::Normal, Evidence::DemoIndicator};
        }
        ram_warning = radio.ram.state == Health::Failed ||
                (radio.ram.state == Health::Unknown && ram_warning_from_station);
        ++generation;
    }

    void title_event(const std::string &value) {
        if (radio.availability == Availability::Unavailable)
            return;
        title = value;
        title_received = true;
        title_colored = parse_styled_text(value).colored_symbols != 0;
        if (!title_colored && !ram_warning)
            last_good_title = value;
        radio.observe_message();
        refresh_cpu_demo_indicator();
        ++generation;
    }

    void artist_event(const std::string &value) {
        if (radio.availability == Availability::Unavailable)
            return;
        artist = value;
        artist_received = true;
        artist_colored = parse_styled_text(value).colored_symbols != 0;
        if (!artist_colored && !ram_warning)
            last_good_artist = value;
        radio.observe_message();
        refresh_cpu_demo_indicator();
        ++generation;
    }

    void volume_event(std::uint32_t value) {
        if (radio.availability == Availability::Unavailable)
            return;
        volume = value;
        volume_received = true;
        radio.observe_message();
        ++generation;
    }

    void reverse_event(bool reversing) {
        // Legacy reverse field remains useful until the authoritative
        // four-mode field is first received. Ordering must not erase Fast.
        if (engine.availability == Availability::Unavailable || mode_field_seen)
            return;
        direction = reversing ? Direction::Reverse : Direction::Slow;
        last_known_direction = direction;
        engine.observe_message();
        refresh_engine_health(std::chrono::steady_clock::now());
        ++generation;
    }

    void mode_event(demo_modes::EngineMode mode,
                    std::chrono::steady_clock::time_point now =
                        std::chrono::steady_clock::now()) {
        if (engine.availability == Availability::Unavailable)
            return;
        Direction next = Direction::Unknown;
        switch (mode) {
        case demo_modes::EngineMode::Slow: next = Direction::Slow; break;
        case demo_modes::EngineMode::Reverse: next = Direction::Reverse; break;
        case demo_modes::EngineMode::Fast: next = Direction::Fast; break;
        case demo_modes::EngineMode::Parking: next = Direction::Parking; break;
        case demo_modes::EngineMode::Halt: next = Direction::Halt; break;
        }
        const bool changed = direction != next;
        direction = next;
        last_known_direction = next;
        mode_field_seen = true;
        mode_received_at = now;
        const bool was_stale = mode_stale;
        mode_stale = false;
        engine.observe_message();
        if (changed || was_stale)
            ++generation;
    }

    bool motion_fresh(std::chrono::steady_clock::time_point now) const {
        return engine.availability==Availability::Available && motion_seen && now-motion_at<=drive::kMotionFresh;
    }
    void motion_event(const drive::Motion &value, std::chrono::steady_clock::time_point now) {
        if (engine.availability==Availability::Unavailable ||
            (motion_seen && !drive::newer(value.sequence,motion.sequence))) return;
        const bool changed=!motion_seen || motion.kmh()!=value.kmh() ||
            video_blocked()!=demo_modes::video_blocked(value.speed_mm_s) ||
            motion.stopped!=value.stopped || motion.emergency!=value.emergency ||
            motion.reversing()!=value.reversing() || !motion_fresh(now);
        motion=value; motion_at=now; motion_seen=true;
        mode_event(value.mode,now);
        parking_hold_event(value.mode==drive::Mode::Parking && value.stopped);
        if (changed) ++generation;
    }
    bool reversing_now(std::chrono::steady_clock::time_point now) const {
        return motion_fresh(now) && motion.reversing();
    }
    void parking_hold_event(bool enabled) {
        if (engine.availability == Availability::Unavailable)
            return;
        const bool changed = !parking_hold_seen || parking_hold_enabled != enabled;
        parking_hold_seen = true;
        parking_hold_enabled = enabled;
        engine.observe_message();
        if (changed)
            ++generation;
    }

    void refresh_engine_mode(std::chrono::steady_clock::time_point now) {
        if (mode_field_seen && !mode_stale &&
            now - mode_received_at > (motion_seen ? drive::kMotionFresh : std::chrono::milliseconds(4000))) {
            // Keep the last known mode visible (with STALE indication) instead
            // of displaying '? DIR' for seconds between phase changes. The
            // speed interlock stays active while its state is unverified.
            mode_stale = true;
            ++generation;
        }
    }

    // Retain the last accepted speed across stale telemetry or a disconnect.
    bool video_blocked() const { return demo_modes::video_blocked(motion.speed_mm_s); }

private:
    static void apply_health(ServiceStatus &service, const demo_health::Message &message) {
        CpuMetrics cpu_metrics;
        cpu_metrics.available = message.cpu_metrics_valid;
        if (cpu_metrics.available) {
            cpu_metrics.cpu_share_percent = message.cpu_share_centi_percent / 100.0;
            cpu_metrics.wall_ms = message.cpu_wall_ms;
            cpu_metrics.off_cpu_ms = message.cpu_off_ms;
            cpu_metrics.deadline_overrun_ms = message.cpu_overrun_ms;
            cpu_metrics.deadline_misses = message.cpu_deadline_misses;
            service.overruns.observe(message.cpu_deadline_misses,message.sequence);
        }
        RamMetrics ram_metrics;
        ram_metrics.available = message.ram_metrics_valid;
        if (ram_metrics.available) {
            ram_metrics.requested_bytes = message.ram_requested_bytes;
            ram_metrics.allocated_bytes = message.ram_allocated_bytes;
            ram_metrics.allocation_failures = message.ram_allocation_failures;
        }
        service.update_cpu(health_from_wire(message.cpu), cpu_metrics);
        service.update_ram(health_from_wire(message.ram), ram_metrics);
    }

    void refresh_cpu_demo_indicator() {
        demo_colored_symbols =
                parse_styled_text(title).colored_symbols +
                parse_styled_text(artist).colored_symbols;
        // Metadata coloring is an indicator of the synthetic CPU demo, not
        // explicit CPU telemetry. Uncolored text does not prove CPU health.
        if (radio.cpu.source != Evidence::Telemetry)
            radio.cpu = demo_colored_symbols
                    ? HealthAxis{Health::Degraded, Evidence::DemoIndicator}
                    : HealthAxis{};
    }
};

} // namespace mm_ui
