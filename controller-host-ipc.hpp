#pragma once
// Small, bounded AF_UNIX SOCK_SEQPACKET protocol between an ipc-labeled SOME/IP container and its native,
// partition-local systemd resource helper.
// Only a fixed tuning command or read-only resource query can be sent; never arbitrary shell
// arguments, file paths or unit names. Not exposed to the QM network.
#include "controller-protocol.hpp"
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/poll.h>
#include <unistd.h>

namespace controller_host_ipc {
constexpr const char *kSocket = "/run/ipc/auto-apps-controller/host.sock";
constexpr const char *kQmDirectory = "/run/auto-apps-qm-agent";
constexpr const char *kQmSocket = "/run/auto-apps-qm-agent/qm.sock";
inline bool exchange(const controller::Bytes &bytes, controller::Bytes &out,
                     const char *socket_path, int timeout_ms, std::size_t max_reply=64) {
    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (std::strlen(socket_path) >= sizeof address.sun_path) {
        close(fd); return false;
    }
    std::strcpy(address.sun_path, socket_path);
    if (connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0) {
        close(fd); return false;
    }
    if (send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(bytes.size())) {
        close(fd); return false;
    }
    pollfd pfd{fd, POLLIN, 0};
    if (poll(&pfd, 1, timeout_ms) != 1 || (pfd.revents & POLLIN) == 0) {
        close(fd); return false;
    }
    controller::Bytes reply(max_reply);
    const ssize_t got = recv(fd, reply.data(), reply.size(), MSG_TRUNC);
    close(fd);
    if (got <= 0 || got >= static_cast<ssize_t>(reply.size())) return false;
    out.assign(reply.begin(), reply.begin() + got); return true;
}
inline bool request(const controller::Command &in, controller::Command &out,
                    const char *socket_path = kSocket, int timeout_ms = 2500) {
    controller::Bytes reply;
    return exchange(controller::encode(in), reply, socket_path, timeout_ms) &&
        controller::decode(reply.data(),reply.size(),out) &&
        out.serial == in.serial && out.target == in.target && out.knob == in.knob;
}
inline bool request(const controller::ResourceQuery &in, controller::ResourceReply &out,
                    const char *socket_path = kSocket, int timeout_ms = 2500) {
    controller::Bytes reply;
    return exchange(controller::encode(in),reply,socket_path,timeout_ms) &&
        controller::decode_resource_reply(reply.data(),reply.size(),out) &&
        out.query.serial == in.serial && out.query.target == in.target;
}
} // namespace controller_host_ipc
