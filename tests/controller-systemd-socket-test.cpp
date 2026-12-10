// Exercise the real systemd LISTEN_PID/LISTEN_FDS contract with a forked
// process, including a complete SOCK_SEQPACKET controller request/response.
#include "controller-systemd-socket.hpp"
#include "controller-host-ipc.hpp"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
constexpr const char *kName = "auto-apps-qm-resource";

struct Fixture {
    char dir[64] = "/tmp/controller-activation-XXXXXX";
    std::string path;
    int fd = -1;
    explicit Fixture(int type, bool start_listening = true) {
        assert(mkdtemp(dir));
        path = std::string(dir) + "/agent.sock";
        fd = socket(AF_UNIX, type | SOCK_CLOEXEC, 0);
        assert(fd >= 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::strcpy(addr.sun_path, path.c_str());
        assert(bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) == 0);
        if (start_listening) assert(listen(fd, 8) == 0);
    }
    ~Fixture() {
        if (fd >= 0) close(fd);
        unlink(path.c_str());
        rmdir(dir);
    }
};

void prepare_activation(int original_fd) {
    if (original_fd != controller_systemd_socket::kFirstFd) {
        assert(dup2(original_fd, controller_systemd_socket::kFirstFd) ==
               controller_systemd_socket::kFirstFd);
        close(original_fd);
    }
    const std::string pid = std::to_string(getpid());
    setenv("LISTEN_PID", pid.c_str(), 1);
    setenv("LISTEN_FDS", "1", 1);
    setenv("LISTEN_FDNAMES", kName, 1);
}

void expect_rejected(int type, bool listening, const char *wrong_field) {
    Fixture fixture(type, listening);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        prepare_activation(fixture.fd);
        std::string expected_path = fixture.path;
        if (std::strcmp(wrong_field, "path") == 0) expected_path += "-different";
        if (std::strcmp(wrong_field, "pid") == 0) setenv("LISTEN_PID", "1", 1);
        if (std::strcmp(wrong_field, "count") == 0) setenv("LISTEN_FDS", "2", 1);
        if (std::strcmp(wrong_field, "name") == 0) setenv("LISTEN_FDNAMES", "wrong", 1);
        if (std::strcmp(wrong_field, "absent") == 0) unsetenv("LISTEN_PID");
        std::string error;
        const int fd = controller_systemd_socket::acquire(expected_path.c_str(), kName, error);
        _exit(fd == -1 && !error.empty() ? 0 : 1);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

void test_good_activation() {
    Fixture fixture(SOCK_SEQPACKET);
    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close(ready[0]);
        prepare_activation(fixture.fd);
        std::string error;
        const int fd = controller_systemd_socket::acquire(fixture.path.c_str(), kName, error);
        if (fd != 3 || getenv("LISTEN_FDS") || getenv("LISTEN_PID") ||
            getenv("LISTEN_FDNAMES")) _exit(1);
        if (write(ready[1], "1", 1) != 1) _exit(2);
        close(ready[1]);
        int peer = accept(fd, nullptr, nullptr);
        if (peer < 0) _exit(3);
        std::uint8_t raw[64];
        const auto read_bytes = recv(peer, raw, sizeof raw, 0);
        controller::Command command;
        if (read_bytes != static_cast<ssize_t>(controller::kCommandBytes) || !controller::decode(raw, static_cast<std::size_t>(read_bytes), command)) _exit(4);
        command.status = controller::Status::Ok;
        command.value = 11;
        const auto reply = controller::encode(command);
        if (send(peer, reply.data(), reply.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(controller::kCommandBytes)) _exit(5);
        close(peer);
        close(fd);
        // Unlike the legacy helper, the activated process leaves the inode
        // intact for systemd to manage even after its own fd is closed.
        _exit(access(fixture.path.c_str(), F_OK) == 0 ? 0 : 6);
    }
    close(ready[1]);
    char signal = 0;
    assert(read(ready[0], &signal, 1) == 1 && signal == '1');
    close(ready[0]);
    controller::Command request;
    request.serial = 76;
    request.target = controller::Target::Qm;
    request.knob = controller::Knob::CpuWeight;
    request.status = controller::Status::Unknown;
    controller::Command reply;
    assert(controller_host_ipc::request(request, reply, fixture.path.c_str()));
    assert(reply.serial == 76 && reply.value == 11 && reply.status == controller::Status::Ok);
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
} // namespace

int main() {
    test_good_activation();
    expect_rejected(SOCK_STREAM, true, "");
    expect_rejected(SOCK_SEQPACKET, false, "");
    expect_rejected(SOCK_SEQPACKET, true, "path");
    expect_rejected(SOCK_SEQPACKET, true, "pid");
    expect_rejected(SOCK_SEQPACKET, true, "count");
    expect_rejected(SOCK_SEQPACKET, true, "name");
    expect_rejected(SOCK_SEQPACKET, true, "absent");
    std::puts("systemd socket activation: seqpacket FD and scope validated");
}
