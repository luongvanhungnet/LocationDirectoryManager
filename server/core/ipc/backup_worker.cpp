// Standalone helper: parent passes a socketpair endpoint as descriptor 3.
// Framed JSON is read with readv and echoed as a validated archive using writev.
#include "shared/protocol/frame.hpp"
#include <cerrno>
#include <sys/mman.h>
#include <sys/sendfile.h>
#include <sys/uio.h>
#include <unistd.h>
int main() {
    ldm::Decoder decoder;
    char a[4096], b[4096];
    for (;;) {
        iovec buffers[] = {{a, sizeof a}, {b, sizeof b}};
        auto n = readv(3, buffers, 2);
        if (n == 0)
            return 0;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return 1;
        }
        try {
            auto messages = decoder.feed(a, std::min<std::size_t>(n, sizeof a));
            if (n > sizeof a) {
                auto more = decoder.feed(b, n - sizeof a);
                messages.insert(messages.end(), more.begin(), more.end());
            }
            for (auto &j : messages) {
                auto s = ldm::frame(j);
                int file = memfd_create("ldm-archive", MFD_CLOEXEC);
                if (file < 0)
                    return 1;
                std::size_t offset = 0;
                while (offset < s.size()) {
                    iovec v{s.data() + offset, s.size() - offset};
                    auto w = writev(file, &v, 1);
                    if (w < 0 && errno == EINTR)
                        continue;
                    if (w <= 0)
                        return 1;
                    offset += w;
                }
                off_t pos = 0;
                while (static_cast<std::size_t>(pos) < s.size()) {
                    auto w = sendfile(3, file, &pos, s.size() - pos);
                    if (w < 0 && errno == EINTR)
                        continue;
                    if (w <= 0)
                        return 1;
                }
                close(file);
            }
        } catch (...) {
            return 1;
        }
    }
}
