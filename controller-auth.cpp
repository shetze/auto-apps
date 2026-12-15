#include "controller-auth.hpp"
#include <thread>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace controller_auth {
namespace {
constexpr char kPrefix[] = "pbkdf2-sha256$600000$";
constexpr int kIterations = 600000;

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
template <std::size_t N>
bool unhex(const std::string &s, std::size_t start, std::array<unsigned char, N> &out) {
    for (std::size_t i = 0; i < N; ++i) {
        const int hi = hex_digit(s[start + 2*i]), lo = hex_digit(s[start + 2*i+1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<unsigned char>(hi * 16 + lo);
    }
    return true;
}
template <std::size_t N>
std::string hex(const std::array<unsigned char, N> &bytes) {
    constexpr char alphabet[] = "0123456789abcdef";
    std::string out;
    for (const auto b : bytes) { out += alphabet[b >> 4]; out += alphabet[b & 15]; }
    return out;
}
bool derive(const Secret &secret, const std::array<unsigned char, 16> &salt,
            std::array<unsigned char, 32> &digest) {
    return secret.valid() && PKCS5_PBKDF2_HMAC(secret.data(), static_cast<int>(secret.size()),
        salt.data(), static_cast<int>(salt.size()), kIterations, EVP_sha256(),
        static_cast<int>(digest.size()), digest.data()) == 1;
}
} // namespace

Secret::~Secret() { clear(); }
bool Secret::append(wint_t ch) {
    // Never silently truncate a too-long password, or ignore invalid characters
    // and accidentally authenticate a different password from the typed input.
    if (invalid_ || ch < 32 || ch > 126 || size_ == bytes_.size()) {
        invalid_ = true;
        return false;
    }
    bytes_[size_++] = static_cast<char>(ch);
    return true;
}
void Secret::backspace() {
    if (invalid_) { clear(); return; }
    if (size_) OPENSSL_cleanse(&bytes_[--size_], 1);
}
void Secret::clear() {
    OPENSSL_cleanse(bytes_.data(), bytes_.size());
    size_ = 0;
    invalid_ = false;
}
bool Secret::matches(const Secret &other) const {
    return valid() && other.valid() && size_ == other.size_ &&
        CRYPTO_memcmp(bytes_.data(), other.bytes_.data(), bytes_.size()) == 0;
}
Verifier Verifier::parse(const std::string &encoded) {
    Verifier v;
    constexpr std::size_t p = sizeof(kPrefix) - 1;
    if (encoded.size() != p + 32 + 1 + 64 || encoded.compare(0, p, kPrefix) != 0 ||
        encoded[p + 32] != '$' || !unhex(encoded, p, v.salt_) ||
        !unhex(encoded, p + 33, v.digest_)) return {};
    v.configured_ = true;
    return v;
}
Verifier Verifier::create(const Secret &secret) {
    Verifier v;
    v.configured_ = secret.valid() && RAND_bytes(v.salt_.data(), v.salt_.size()) == 1 &&
        derive(secret, v.salt_, v.digest_);
    return v;
}
bool Verifier::verify(const Secret &secret) const {
    std::array<unsigned char, 32> actual{};
    const bool ok = configured_ && derive(secret, salt_, actual) &&
        CRYPTO_memcmp(digest_.data(), actual.data(), actual.size()) == 0;
    OPENSSL_cleanse(actual.data(), actual.size());
    return ok;
}
std::string Verifier::encode() const {
    return configured_ ? std::string(kPrefix) + hex(salt_) + "$" + hex(digest_) : "";
}
Verifier Verifier::load(const std::string &path) {
    // Fail closed on missing, malformed, symlink, nonregular or oversized files.
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return {};
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 256 ||
        (st.st_mode & (S_IRWXG | S_IRWXO))) { close(fd); return {}; }
    std::string encoded;
    char buf[128];
    bool ok = true;
    while (true) {
        const auto n = read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { ok = false; break; }
        if (n == 0) break;
        encoded.append(buf, static_cast<std::size_t>(n));
        if (encoded.size() > 256) { ok = false; break; }
    }
    close(fd);
    if (!ok) return {};
    if (!encoded.empty() && encoded.back() == '\n') encoded.pop_back();
    return parse(encoded);
}
std::string password_file() {
    return kDefaultFile;
}
bool store(const std::string &path, const Verifier &verifier) {
    if (!verifier.configured() || path.empty()) return false;
    if (path == kDefaultFile && mkdir("/etc/auto-apps", 0700) != 0 && errno != EEXIST)
        return false;
    std::string encoded = verifier.encode() + "\n";
    std::string pattern = path + ".tmp.XXXXXX";
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back('\0');
    const int fd = mkstemp(name.data());
    if (fd < 0) return false;
    bool ok = fchmod(fd, 0600) == 0;
    for (std::size_t pos = 0; ok && pos < encoded.size();) {
        const auto n = write(fd, encoded.data() + pos, encoded.size() - pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        pos += static_cast<std::size_t>(n);
    }
    if (ok) ok = fsync(fd) == 0;
    if (close(fd) != 0) ok = false;
    if (ok) ok = rename(name.data(), path.c_str()) == 0;
    if (!ok) unlink(name.data());
    return ok;
}

unsigned Gate::retry_seconds(Clock::time_point now) const {
    if (!cooling_down(now)) return 0;
    const auto remaining = retry_at_ - now;
    const auto whole = std::chrono::duration_cast<std::chrono::seconds>(remaining);
    return static_cast<unsigned>(whole.count() + (whole < remaining ? 1 : 0));
}
void Gate::begin_open() {
    if (visible_ || prompting()) return;
    if (authenticated_) { visible_ = true; return; }
    input_.clear(); failed_ = false; challenge_ = Challenge::Open;
}
void Gate::begin_tune(bool available) {
    if (!authenticated_ || !visible_ || prompting() || !available || tuning_) return;
    input_.clear(); failed_ = false; challenge_ = Challenge::Tune;
}
void Gate::cancel() {
    input_.clear(); failed_ = false; challenge_ = Challenge::None; demo_pending_=false;
}
void Gate::close() {
    cancel(); visible_ = false;
}
bool Gate::start_demo_default(Clock::time_point now, bool available) {
    if (!prompting() || !configured() || cooling_down(now) || demo_pending_ ||
        (challenge_==Challenge::Tune && (!visible_ || !authenticated_ || !available))) return false;
    if (demo_result_ && demo_result_->load()==0) return false; // at most one worker, including a cancelled job
    input_.clear(); demo_result_=std::make_shared<std::atomic<int>>(0); auto result=demo_result_;
    try {
        std::thread([verifier=verifier_,result] {
            Secret pin; for(wint_t c : {L'1',L'2',L'3',L'4'})pin.append(c);
            result->store(verifier.verify(pin)?1:-1);
        }).detach();
    } catch(...) {demo_result_.reset();return false;}
    demo_pending_=true;return true;
}
bool Gate::poll_demo_default(Clock::time_point now, bool available, Result &result) {
    if (!demo_pending_ || !demo_result_ || demo_result_->load()==0) return false;
    const bool accepted=demo_result_->load()==1;demo_pending_=false;demo_result_.reset();
    if (!prompting() || (challenge_==Challenge::Tune && (!visible_||!authenticated_||!available))) {
        cancel();result=Result::Unavailable;
    } else result=apply_verified(accepted,now);
    return true;
}
Result Gate::submit(Clock::time_point now, bool available) {
    if (!prompting()) return Result::Unavailable;
    if (challenge_ == Challenge::Tune && (!visible_ || !authenticated_ || !available)) {
        cancel(); return Result::Unavailable;
    }
    if (!configured()) { input_.clear(); return Result::NotConfigured; }
    if (cooling_down(now)) { input_.clear(); return Result::RetryLater; }
    if(demo_pending_) return Result::RetryLater;
    const bool accepted = verifier_.verify(input_);
    input_.clear();
    return apply_verified(accepted,now);
}
Result Gate::apply_verified(bool accepted,Clock::time_point now) {
    if (!accepted) {
        failed_ = true;
        retry_at_ = now + std::chrono::seconds(2);
        return Result::Rejected;
    }
    if (challenge_ == Challenge::Tune) tuning_ = true;
    else { authenticated_ = true; visible_ = true; }
    cancel();
    return Result::Success;
}
} // namespace controller_auth
