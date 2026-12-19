
#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <ctype.h>
#include <poll.h>
#include <signal.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/uio.h>

#define SIZE 1024
#define FIELD_SIZE 256

// Chuyen socket sang non-blocking
int setNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags == -1)
        return -1;

    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

// Cho socket san sang doc hoac ghi
int waitSocket(int fd, short events) {
    struct pollfd pfd;

    pfd.fd = fd;
    pfd.events = events;

    int result;

    do {
        result = poll(&pfd, 1, -1);
    } while (result < 0 && errno == EINTR);

    return result;
}

// Gui hoac nhan day du du lieu bang writev/readv
int transferV(int fd, struct iovec *iov,
              int count, int writing) {

    while (count > 0) {
        ssize_t n;

        if (writing)
            n = writev(fd, iov, count);
        else
            n = readv(fd, iov, count);

        if (n < 0) {
            if (errno == EINTR)
                continue;

            if (errno == EAGAIN ||
                errno == EWOULDBLOCK) {

                if (waitSocket(fd, writing ?
                               POLLOUT : POLLIN) <= 0)
                    return -1;

                continue;
            }

            return -1;
        }

        if (n == 0)
            return -1;

        // Bo qua cac vung du lieu da xu ly xong
        while (count > 0 &&
               (size_t)n >= iov[0].iov_len) {

            n -= iov[0].iov_len;
            iov++;
            count--;
        }

        // Cap nhat vung du lieu chua xu ly xong
        if (count > 0) {
            iov[0].iov_base =
                (char *)iov[0].iov_base + n;

            iov[0].iov_len -= n;
        }
    }

    return 0;
}


// Moi thong diep gom mot khung SIZE byte, ket thuc chuoi bang NUL.
static inline int transferFrame(int fd, char *frame, int writing) {
    struct iovec data = {frame, SIZE};
    if (transferV(fd, &data, 1, writing) < 0)
        return -1;
    return memchr(frame, '\0', SIZE) ? 0 : -1;
}

static inline int parsePort(const char *text) {
    char *end;
    if (!*text || strspn(text, "0123456789") != strlen(text))
        return 0;
    long port = strtol(text, &end, 10);
    return *end || port < 1 || port > 65535 ? 0 : (int)port;
}

#endif
