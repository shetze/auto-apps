#pragma once

// Local ncurses access gate. This is deliberately not SOME/IP authentication.
#include <array>
#include <atomic>
#include <memory>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <string>

namespace controller_auth {
constexpr std::size_t kMinPassword = 4;
constexpr std::size_t kMaxPassword = 128;
constexpr const char *kDefaultFile = "/etc/auto-apps/controller-password.hash";

class Secret {
public:
    Secret() = default;
    ~Secret();
    Secret(const Secret &) = delete;
    Secret &operator=(const Secret &) = delete;
    bool append(wint_t ch);
    void backspace();
    void clear();
    bool valid() const { return !invalid_ && size_ >= kMinPassword; }
    bool invalid() const { return invalid_; }
    std::size_t size() const { return size_; }
    const char *data() const { return bytes_.data(); }
    bool matches(const Secret &other) const;
private:
    std::array<char, kMaxPassword> bytes_{};
    std::size_t size_ = 0;
    bool invalid_ = false;
};

// Fixed, versioned PBKDF2-HMAC-SHA256 parameters (600,000 iterations).
class Verifier {
public:
    static Verifier parse(const std::string &encoded);
    static Verifier load(const std::string &path);
    static Verifier create(const Secret &secret);
    bool configured() const { return configured_; }
    bool verify(const Secret &secret) const;
    std::string encode() const;
private:
    std::array<unsigned char, 16> salt_{};
    std::array<unsigned char, 32> digest_{};
    bool configured_ = false;
};

std::string password_file();
// Atomic replacement, mode 0600. A missing custom parent is an error.
bool store(const std::string &path, const Verifier &verifier);

using Clock = std::chrono::steady_clock;
enum class Challenge { None, Open, Tune };
enum class Indicator { Hidden, View, Tuning, Unsaved };
enum class Result { Success, Rejected, RetryLater, NotConfigured, Unavailable };

class Gate {
public:
    explicit Gate(Verifier verifier) : verifier_(verifier) {}
    bool visible() const { return visible_; }
    bool authenticated() const { return authenticated_; }
    bool tuning_granted() const { return authenticated_ && tuning_; }
    Indicator indicator(bool dirty) const {
        return !authenticated_ ? Indicator::Hidden : !tuning_ ? Indicator::View :
               dirty ? Indicator::Unsaved : Indicator::Tuning;
    }
    // Session grant survives view close; commands still require visible UI and live service.
    bool tuning() const { return visible_ && tuning_; }
    bool can_tune(bool available) const { return tuning() && available; }
    bool configured() const { return verifier_.configured(); }
    Challenge challenge() const { return challenge_; }
    bool prompting() const { return challenge_ != Challenge::None; }
    Secret &input() { return input_; }
    const Secret &input() const { return input_; }
    bool failed() const { return failed_; }
    bool cooling_down(Clock::time_point now) const { return now < retry_at_; }
    unsigned retry_seconds(Clock::time_point now) const;
    void begin_open();
    void begin_tune(bool available);
    void cancel();
    // Close only hides the view; destroying the gate ends the session.
    void close();
    Result submit(Clock::time_point now, bool available = false);
    // Only the explicit scripted demo path calls this; it does not grant access.
    bool start_demo_default(Clock::time_point now, bool available = false);
    bool poll_demo_default(Clock::time_point now, bool available, Result &result);
private:
    Result apply_verified(bool accepted, Clock::time_point now);
    std::shared_ptr<std::atomic<int>> demo_result_;
    bool demo_pending_=false;
    Verifier verifier_;
    Secret input_;
    Challenge challenge_ = Challenge::None;
    bool authenticated_ = false;
    bool visible_ = false;
    bool tuning_ = false;
    bool failed_ = false;
    Clock::time_point retry_at_ = Clock::time_point::min();
};
} // namespace controller_auth
