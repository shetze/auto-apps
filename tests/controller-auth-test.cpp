#include "controller-auth.hpp"
#include <cstdlib>
#include <thread>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>

using namespace controller_auth;

// Keep checks (including their side effects) active in Release/RPM builds.
#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << "CHECK failed at line " << __LINE__ << ": " << #expr << '\n'; \
    std::abort(); \
} } while (false)

static void type(Secret &input, const char *password) {
    for (const char *p = password; *p; ++p) CHECK(input.append(*p));
}

int main(int argc, char **argv) {
    CHECK(argc == 1 || argc == 2);
    Secret correct, wrong, too_short;
    type(correct, "C+tQ- 9261");
    type(wrong, "incorrect");
    type(too_short, "123");
    CHECK(!too_short.valid());
    CHECK(!Verifier::create(too_short).configured());
    CHECK(!correct.matches(wrong));
    Secret confirmation;
    type(confirmation, "C+tQ- 9261x");
    confirmation.backspace();
    CHECK(correct.matches(confirmation));
    confirmation.clear();
    CHECK(confirmation.size() == 0 && !confirmation.valid());
    for (unsigned i = 0; i < kMaxPassword; ++i) CHECK(confirmation.append('a'));
    CHECK(!confirmation.append('a') && !confirmation.valid());
    confirmation.backspace();
    CHECK(confirmation.size() == 0 && !confirmation.invalid());
    CHECK(!confirmation.append(0x20ac) && !confirmation.valid());
    confirmation.clear();

    const auto verifier = Verifier::create(correct);
    CHECK(verifier.configured());
    CHECK(verifier.verify(correct) && !verifier.verify(wrong));
    CHECK(verifier.encode() != Verifier::create(correct).encode()); // random salt
    const auto parsed = Verifier::parse(verifier.encode());
    CHECK(parsed.configured() && parsed.verify(correct));
    CHECK(!Verifier::parse("1234").configured());
    CHECK(!Verifier::parse(verifier.encode() + "\n").configured());
    auto malformed = verifier.encode(); malformed.back() = 'z';
    CHECK(!Verifier::parse(malformed).configured());
    malformed = verifier.encode(); malformed.replace(14, 6, "000001");
    CHECK(!Verifier::parse(malformed).configured());

    // Verify interoperability against an independently computed test vector.
    Secret vector_password; type(vector_password, "1234");
    CHECK(Verifier::parse("pbkdf2-sha256$600000$000102030405060708090a0b0c0d0e0f$9f39d9c71c22c4c459bc2cbacc6d74e2184185d671d91f0a34a6834413a0849d").verify(vector_password));

    // Check the actual shipped demo verifier, not just an independent vector.
    std::ifstream factory(argc == 2 ? argv[1] : "config/controller-password.hash");
    std::string factory_encoded;
    CHECK(static_cast<bool>(std::getline(factory, factory_encoded)));
    const auto factory_verifier = Verifier::parse(factory_encoded);
    CHECK(factory_verifier.configured() && factory_verifier.verify(vector_password));
    CHECK(!factory_verifier.verify(correct));

    auto automated=[](Gate &g,bool available) {
        CHECK(g.start_demo_default(Clock::now(),available));
        Result result=Result::Unavailable;auto limit=Clock::now()+std::chrono::seconds(5);
        while(!g.poll_demo_default(Clock::now(),available,result)) {CHECK(Clock::now()<limit);std::this_thread::sleep_for(std::chrono::milliseconds(10));}
        return result;
    };
    Gate demo(factory_verifier);
    demo.begin_open(); CHECK(automated(demo,false)==Result::Success);
    demo.begin_tune(true); CHECK(automated(demo,true)==Result::Success);
    Gate changed(verifier); changed.begin_open();
    CHECK(automated(changed,false)==Result::Rejected);
    CHECK(!changed.visible() && changed.input().size()==0);
    char dir[] = "/tmp/controller-auth-test-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string file = std::string(dir) + "/auth.hash";
    CHECK(!Verifier::load(file).configured());
    CHECK(store(file, verifier));
    struct stat st{};
    CHECK(stat(file.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
    CHECK(Verifier::load(file).verify(correct));
    CHECK(chmod(file.c_str(), 0644) == 0);
    CHECK(!Verifier::load(file).configured());
    CHECK(store(file, verifier));
    CHECK(!store(file, Verifier{})); // must preserve existing verifier
    CHECK(Verifier::load(file).verify(correct));
    const std::string link = std::string(dir) + "/link";
    CHECK(symlink(file.c_str(), link.c_str()) == 0);
    CHECK(!Verifier::load(link).configured());
    const std::string fifo = std::string(dir) + "/fifo";
    CHECK(mkfifo(fifo.c_str(), 0600) == 0);
    CHECK(!Verifier::load(fifo).configured());
    { std::ofstream out(file); out << "malformed\n"; }
    CHECK(!Verifier::load(file).configured());
    unlink(fifo.c_str()); unlink(link.c_str()); unlink(file.c_str()); rmdir(dir);

    auto now = Clock::now();
    Gate missing(Verifier{});
    missing.begin_open();
    type(missing.input(), "1234");
    CHECK(missing.submit(now) == Result::NotConfigured);
    CHECK(!missing.visible() && !missing.tuning() && missing.input().size() == 0);
    missing.cancel();
    CHECK(!missing.prompting());

    Gate gate(parsed);
    CHECK(!gate.visible() && !gate.tuning() && !gate.prompting());
    CHECK(gate.indicator(false) == Indicator::Hidden);
    gate.begin_tune(true); // cannot tune before view authentication
    CHECK(!gate.tuning() && !gate.prompting());
    gate.begin_open();
    CHECK(gate.challenge() == Challenge::Open && !gate.visible());
    type(gate.input(), "incorrect");
    CHECK(gate.submit(now) == Result::Rejected);
    CHECK(!gate.visible() && gate.failed() && gate.input().size() == 0);
    CHECK(gate.retry_seconds(now) == 2);
    gate.cancel(); gate.begin_open();
    type(gate.input(), "C+tQ- 9261");
    CHECK(gate.submit(now) == Result::RetryLater);
    now += std::chrono::seconds(2);
    type(gate.input(), "C+tQ- 9261");
    CHECK(gate.submit(now) == Result::Success); // view works offline
    CHECK(gate.visible() && !gate.tuning() && !gate.prompting());
    gate.begin_tune(false);
    CHECK(!gate.tuning() && !gate.prompting()); // no server authorization
    gate.close();
    CHECK(!gate.visible() && !gate.tuning());
    gate.begin_open(); // already authenticated; no second password
    CHECK(gate.visible() && !gate.tuning() && !gate.prompting());
    CHECK(gate.indicator(false) == Indicator::View);
    gate.begin_tune(true);
    CHECK(gate.visible() && !gate.tuning() && gate.challenge() == Challenge::Tune);
    CHECK(gate.indicator(false) == Indicator::View);
    type(gate.input(), "incorrect");
    CHECK(gate.submit(now, true) == Result::Rejected);
    CHECK(!gate.tuning() && gate.failed());
    gate.cancel(); gate.begin_tune(true);
    type(gate.input(), "C+tQ- 9261");
    CHECK(gate.submit(now, true) == Result::RetryLater);
    now += std::chrono::seconds(2);
    type(gate.input(), "C+tQ- 9261");
    CHECK(gate.submit(now, false) == Result::Unavailable); // permission lost
    CHECK(!gate.tuning() && !gate.prompting() && gate.visible());
    gate.begin_tune(true); gate.cancel();
    CHECK(!gate.tuning() && !gate.prompting());
    gate.begin_tune(true);
    type(gate.input(), "C+tQ- 9261");
    CHECK(gate.submit(now, true) == Result::Success);
    CHECK(gate.visible() && gate.tuning() && !gate.prompting());
    CHECK(gate.indicator(false) == Indicator::Tuning);
    CHECK(gate.indicator(true) == Indicator::Unsaved);
    gate.begin_tune(true); // T is idempotent after session tuning is enabled
    CHECK(gate.tuning());
    gate.begin_tune(false); // availability is checked independently by UI
    CHECK(gate.tuning()); // session grant, not permission to send while offline
    CHECK(!gate.can_tune(false) && gate.can_tune(true));
    gate.close();
    CHECK(!gate.visible() && !gate.tuning() && !gate.prompting());
    gate.begin_tune(true); // hidden UI cannot send or enable anything
    CHECK(!gate.tuning() && !gate.can_tune(true));
    gate.begin_open();
    CHECK(gate.visible() && gate.tuning() && !gate.prompting());
    // New radio-client process = new gate, never inherits authorization.
    Gate new_session(parsed);
    new_session.begin_open();
    CHECK(new_session.prompting() && !new_session.visible() && !new_session.tuning());
    new_session.cancel();
    CHECK(!new_session.visible());
    Gate factory_session(factory_verifier);
    factory_session.begin_open();
    type(factory_session.input(), "1234");
    CHECK(factory_session.submit(now) == Result::Success);
    factory_session.begin_tune(true);
    CHECK(factory_session.challenge() == Challenge::Tune && !factory_session.tuning());
    type(factory_session.input(), "1234");
    CHECK(factory_session.submit(now, true) == Result::Success);
    CHECK(factory_session.tuning() && !factory_session.prompting());
    std::cout << "controller authentication tests passed\n";
}
