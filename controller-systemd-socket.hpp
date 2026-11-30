#pragma once
// Minimal, dependency-free systemd socket activation receiver for the native
// controller resource helpers.  Equivalent to the single-fd sd_listen_fds()
// contract, with an explicit AF_UNIX/SOCK_SEQPACKET, path and name check.
//
// systemd owns bind(), listen(), ownership and the socket inode.  The helper
// must never create, chmod, unlink or replace the socket path itself.
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace controller_systemd_socket {
constexpr int kFirstFd = 3;  // SD_LISTEN_FDS_START

inline bool parse_decimal(const char *value, unsigned long &result) {
    if (!value || !*value) return false;
    unsigned long number = 0;
    for (const char *c = value; *c; ++c) {
        if (*c < '0' || *c > '9') return false;
        const unsigned long digit = static_cast<unsigned long>(*c - '0');
        if (number > (static_cast<unsigned long>(-1) - digit) / 10) return false;
        number = number * 10 + digit;
    }
    result = number;
    return true;
}

inline int acquire(const char *expected_path, const char *expected_name,
                   std::string &error) {
    // Snapshot the activation environment before clearing it.  In particular,
    // child processes must not inherit LISTEN_FDS and mistakenly treat fd 3 as
    // their own listening socket.
    const char *pid_env = std::getenv("LISTEN_PID");
    const char *fds_env = std::getenv("LISTEN_FDS");
    const char *names_env = std::getenv("LISTEN_FDNAMES");
    unsigned long pid = 0, count = 0;
    const bool valid_env = parse_decimal(pid_env, pid) &&
        parse_decimal(fds_env, count) && pid == static_cast<unsigned long>(getpid()) &&
        count == 1 && (!names_env || std::strcmp(names_env, expected_name) == 0);
    unsetenv("LISTEN_PID");
    unsetenv("LISTEN_FDS");
    unsetenv("LISTEN_FDNAMES");
    if (!valid_env) {
        error = "expected one systemd activation FD for this PID/name";
        return -1;
    }

    const int fd = kFirstFd;
    struct stat status{};
    if (fstat(fd, &status) != 0 || !S_ISSOCK(status.st_mode)) {
        error = "inherited fd 3 is not a socket";
        return -1;
    }
    int type = 0, accepting = 0;
    socklen_t length = sizeof type;
    if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &length) != 0 ||
        length != sizeof type || type != SOCK_SEQPACKET) {
        error = "inherited socket is not SOCK_SEQPACKET";
        return -1;
    }
    length = sizeof accepting;
    if (getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &accepting, &length) != 0 ||
        length != sizeof accepting || accepting != 1) {
        error = "inherited socket is not listening";
        return -1;
    }
    sockaddr_un address{};
    length = sizeof address;
    if (getsockname(fd, reinterpret_cast<sockaddr *>(&address), &length) != 0 ||
        address.sun_family != AF_UNIX || address.sun_path[0] != '/' ||
        strnlen(address.sun_path, sizeof address.sun_path) >= sizeof address.sun_path ||
        std::strcmp(address.sun_path, expected_path) != 0) {
        error = "inherited socket path does not match configured resource scope";
        return -1;
    }
    const int flags = fcntl(fd, F_GETFD);
    if (flags == -1 || fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == -1) {
        error = "cannot set close-on-exec on inherited socket";
        return -1;
    }
    return fd;
}
} // namespace controller_systemd_socket
