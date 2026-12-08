#pragma once
#include "shared/protocol/frame.hpp"
#include <array>
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
inline ldm::Json archiveViaWorker(const ldm::Json &data) {
    std::array<char, 4096> path{};
    auto len = readlink("/proc/self/exe", path.data(), path.size() - 1);
    if (len < 0)
        throw std::runtime_error("Resolve worker path");
    std::string executable(path.data(), len);
    executable = executable.substr(0, executable.find_last_of('/') + 1) + "ldm-backup-worker";
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds))
        throw std::runtime_error("socketpair failed");
    pid_t child = fork();
    if (child == 0) {
        if (fds[1] != 3) {
            dup2(fds[1], 3);
            close(fds[1]);
        }
        fcntl(3, F_SETFD, 0);
        if (fds[0] != 3)
            close(fds[0]);
        execl(executable.c_str(), executable.c_str(), static_cast<char *>(nullptr));
        _exit(127);
    }
    close(fds[1]);
    if (child < 0) {
        close(fds[0]);
        throw std::runtime_error("fork failed");
    }
    auto cleanup = [&] {
        close(fds[0]);
        kill(child, SIGKILL);
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
        }
    };
    timeval timeout{10, 0};
    setsockopt(fds[0], SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    setsockopt(fds[0], SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    try {
        auto packet = ldm::frame(data);
        std::size_t offset = 0;
        while (offset < packet.size()) {
            iovec v{packet.data() + offset, packet.size() - offset};
            auto n = writev(fds[0], &v, 1);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                throw std::runtime_error("Archive write failed");
            offset += n;
        }
        shutdown(fds[0], SHUT_WR);
        ldm::Decoder decoder;
        char buffer[8192];
        for (;;) {
            auto n = read(fds[0], buffer, sizeof buffer);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                throw std::runtime_error("Archive worker failed");
            auto replies = decoder.feed(buffer, n);
            if (!replies.empty()) {
                auto result = replies.front();
                cleanup();
                return result;
            }
        }
    } catch (...) {
        cleanup();
        throw;
    }
}
