// Native root-partition helper for the SOME/IP controller container.
// SECURITY: A fixed socket mounted ONLY into the Controller container, a
// root-peer check, and a hard-coded unit/knob allowlist. Does not accept
// arbitrary systemctl commands and never acts as a SOME/IP participant.
#include "controller-host-ipc.hpp"
#include "controller-systemd-notify.hpp"
#include "controller-systemd-socket.hpp"
#include "controller-systemd.hpp"
#include "controller-agent-scope.hpp"
#include "demo-profile-store.hpp"
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <poll.h>

namespace {
std::atomic<bool> stopping{false};
void signal_handler(int) { stopping.store(true); }
using controller_agent_scope::Scope;
controller::Command handle(controller::Command command, bool tuning, Scope scope) {
    const char *unit = controller_agent_scope::unit_name(command.target, scope);
    if (!unit) { command.status = controller::Status::Unsupported; return command; }
    const unsigned key = controller::index(command.knob);
    if (key >= 3) { command.status = controller::Status::Unsupported; return command; }
    if (command.status == controller::Status::Unknown) {
        controller::Node node;
        if (controller_systemd::inspect(unit, node,
                                         command.target == controller::Target::Qm) &&
            node.values[key] != 0xffffffffu) {
            command.value = node.values[key];
            command.status = controller::Status::Ok;
        } else command.status = controller::Status::Unavailable;
    } else if (command.status == controller::Status::Pending) {
        if (!tuning) command.status = controller::Status::Denied;
        else if (!controller::valid(command)) command.status = controller::Status::Invalid;
        else {
            command.status = controller_systemd::apply(unit, command,
                                              command.target == controller::Target::Qm);
            if (command.status == controller::Status::Ok) {
                controller::Node actual;
                if (controller_systemd::inspect(unit, actual,
                        command.target == controller::Target::Qm) &&
                    actual.values[key] != 0xffffffffu)
                    command.value = actual.values[key];
                else command.status = controller::Status::Unavailable;
            }
        }
    } else command.status = controller::Status::Invalid;
    return command;
}
void serve(int peer, bool tuning, Scope scope) {
    // A peer must be host-root (the rootful controller container) and
    // obtain access through the deliberately private socket mount.
    struct ucred credentials{};
    socklen_t length = sizeof credentials;
    if (getsockopt(peer, SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0 ||
        length != sizeof credentials || credentials.uid != 0) {
        std::cerr << "HOST-AGENT: rejected non-root socket peer\n";
        return;
    }
    pollfd pfd{peer, POLLIN, 0};
    if (poll(&pfd, 1, 3000) != 1 || !(pfd.revents & POLLIN)) return;
    std::uint8_t raw[demo_profiles::kMaxPacket]{};
    const ssize_t length_read = recv(peer, raw, sizeof raw, MSG_TRUNC);
    if(length_read<=0 || length_read>=static_cast<ssize_t>(sizeof raw)) return;
    demo_profiles::Packet profile;
    if(demo_profiles::decode(raw,static_cast<std::size_t>(length_read),profile)) {
        demo_profiles::Packet reply=profile; reply.data.clear(); reply.status=controller::Status::Denied;
        if(scope==Scope::Root && tuning) reply=demo_profiles::storage(profile);
        const auto bytes=demo_profiles::encode(reply);
        if(send(peer,bytes.data(),bytes.size(),MSG_NOSIGNAL)!=static_cast<ssize_t>(bytes.size()))
            std::cerr<<"HOST-AGENT: profile response could not be delivered\n";
        return;
    }
    controller::ResourceQuery query;
    if (length_read == 12 && controller::decode_resource_query(raw,12,query)) {
        controller::ResourceReply result;
        result.query = query;
        const char *unit = controller_agent_scope::unit_name(query.target,scope);
        controller::Node node;
        if (!unit) result.statuses.fill(controller::Status::Unsupported);
        else if (controller_systemd::inspect(unit,node,query.target == controller::Target::Qm)) {
            result.parent_mask=node.parent_mask;
            for (unsigned i=0;i<3;++i) {
                result.values[i] = node.values[i];
                result.statuses[i] = node.values[i] == 0xffffffffu ?
                    controller::Status::Unavailable : controller::Status::Ok;
            }
        }
        const auto bytes = controller::encode(result);
        if (send(peer,bytes.data(),bytes.size(),MSG_NOSIGNAL) != static_cast<ssize_t>(bytes.size()))
            std::cerr << "HOST-AGENT: resource response could not be delivered\n";
        return;
    }
    controller::Command command;
    if (length_read != 28 ||
        !controller::decode(raw, static_cast<std::size_t>(length_read), command))
        return;
    command = handle(command, tuning, scope);
    const auto reply = controller::encode(command);
    if (send(peer, reply.data(), reply.size(), MSG_NOSIGNAL) !=
        static_cast<ssize_t>(reply.size()))
        std::cerr << "HOST-AGENT: response could not be delivered\n";
}
}
int main(int argc,char **argv) {
    if(argc!=2 || (std::string(argv[1])!="--root" && std::string(argv[1])!="--qm")) {
        std::cerr<<"RESOURCE-AGENT: expected --root or --qm\n"; return 1;
    }
    const Scope scope=std::string(argv[1])=="--qm"?Scope::Qm:Scope::Root;
    const bool tuning=demo_profiles::active().tuning_enabled!=0;
    const char *socket_path = scope == Scope::Qm
        ? controller_host_ipc::kQmSocket : controller_host_ipc::kSocket;
    const char *descriptor_name = scope == Scope::Qm
        ? "auto-apps-qm-resource" : "auto-apps-root-controller";
    std::signal(SIGTERM, signal_handler);
    std::signal(SIGINT, signal_handler);
    std::string error;
    const int fd = controller_systemd_socket::acquire(socket_path, descriptor_name, error);
    if (fd < 0) {
        std::cerr << "HOST-AGENT: systemd socket activation: " << error
                  << " (expected " << socket_path << ")\n";
        return 1;
    }
    // The socket unit has already called bind() and listen().  Never unlink
    // its pathname, even across resource-helper restarts.  The socket owner
    // (the partition-local systemd manager) retains the listening inode.
    if (!controller_systemd_notify::ready()) {
        std::cerr << "RESOURCE-AGENT: unable to notify systemd of readiness\n";
        close(fd);
        return 1;
    }
    std::cout << "RESOURCE-AGENT: scope=" << (scope == Scope::Qm ? "QM" : "Root")
              << " socket=" << socket_path << " resource tuning " <<
        (tuning ? "ENABLED" : "LOCKED") << std::endl;
    while (!stopping.load()) {
        pollfd pfd{fd, POLLIN, 0};
        if (poll(&pfd, 1, 250) <= 0 || !(pfd.revents & POLLIN)) continue;
        const int peer = accept4(fd, nullptr, nullptr, SOCK_CLOEXEC);
        if (peer < 0) continue;
        serve(peer, tuning, scope);
        close(peer);
    }
    close(fd);  // systemd continues to own the socket inode
    return 0;
}
