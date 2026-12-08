#include "core/thread_pool/pool.hpp"
#include "service.hpp"
#include <atomic>
#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <signal.h>
#include <sodium.h>
#include <spdlog/spdlog.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
using ldm::Json;
static volatile sig_atomic_t running = 1;
static void halt(int) {
    running = 0;
}
struct Client {
    int fd;
    uint64_t generation;
    SSL *ssl;
    bool handshake = false, busy = false;
    uint32_t want = EPOLLIN;
    ldm::Decoder decoder;
    std::deque<Json> requests;
    std::string output;
    std::chrono::steady_clock::time_point active = std::chrono::steady_clock::now();
    ~Client() {
        SSL_free(ssl);
        close(fd);
    }
};
struct Completion {
    int fd;
    uint64_t generation;
    std::string output;
};
int main() {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, halt);
    signal(SIGINT, halt);
    if (sodium_init() < 0)
        return 1;
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    const char *cert = getenv("TLS_CERT");
    const char *key = getenv("TLS_KEY");
    if (!cert || !key || SSL_CTX_use_certificate_chain_file(ctx, cert) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(ctx) != 1) {
        spdlog::error("Valid TLS_CERT and TLS_KEY required");
        return 1;
    }
    int listener = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0), yes = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(getenv("PORT") ? std::stoi(getenv("PORT")) : 7443);
    if (bind(listener, (sockaddr *)&addr, sizeof addr) || listen(listener, 128)) {
        spdlog::error("bind/listen failed");
        return 1;
    }
    int ep = epoll_create1(EPOLL_CLOEXEC), wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    auto watch = [&](int fd, uint32_t events, int op) {
        epoll_event e{};
        e.data.fd = fd;
        e.events = events;
        return epoll_ctl(ep, op, fd, &e);
    };
    watch(listener, EPOLLIN, EPOLL_CTL_ADD);
    watch(wake, EPOLLIN, EPOLL_CTL_ADD);
    std::mutex mutex;
    std::deque<Completion> done;
    std::map<int, std::unique_ptr<Client>> clients;
    uint64_t generation = 0;
    {
        Pool pool(4);
        spdlog::info("TLS 1.3 server listening; port {}", ntohs(addr.sin_port));
        auto lastLog = std::chrono::steady_clock::now();
        while (running) {
            if (std::chrono::steady_clock::now() - lastLog > std::chrono::seconds(60)) {
                spdlog::info("monitor active_connections={}", clients.size());
                lastLog = std::chrono::steady_clock::now();
            }
            epoll_event events[128];
            int count = epoll_wait(ep, events, 128, 1000);
            for (int i = 0; i < count; i++) {
                int fd = events[i].data.fd;
                if (fd == listener) {
                    for (;;) {
                        int c = accept4(listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                        if (c < 0)
                            break;
                        if (clients.size() >= 1000) {
                            close(c);
                            continue;
                        }
                        auto ptr = std::make_unique<Client>();
                        ptr->fd = c;
                        ptr->generation = ++generation;
                        ptr->ssl = SSL_new(ctx);
                        SSL_set_fd(ptr->ssl, c);
                        SSL_set_accept_state(ptr->ssl);
                        clients[c] = std::move(ptr);
                        watch(c, EPOLLIN, EPOLL_CTL_ADD);
                    }
                    continue;
                }
                if (fd == wake) {
                    uint64_t n;
                    while (read(wake, &n, sizeof n) > 0) {
                    }
                    std::lock_guard lock(mutex);
                    for (auto &item : done) {
                        auto it = clients.find(item.fd);
                        if (it != clients.end() && it->second->generation == item.generation) {
                            it->second->busy = false;
                            it->second->output += item.output;
                            it->second->want = EPOLLOUT;
                            watch(item.fd, EPOLLOUT, EPOLL_CTL_MOD);
                        }
                    }
                    done.clear();
                    continue;
                }
                auto it = clients.find(fd);
                if (it == clients.end())
                    continue;
                auto &c = *it->second;
                bool dead = false;
                if (events[i].events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP))
                    dead = true;
                auto error = [&](int rc) {
                    int e = SSL_get_error(c.ssl, rc);
                    if (e == SSL_ERROR_WANT_READ)
                        c.want = EPOLLIN;
                    else if (e == SSL_ERROR_WANT_WRITE)
                        c.want = EPOLLOUT;
                    else
                        dead = true;
                };
                if (!dead && !c.handshake) {
                    int rc = SSL_accept(c.ssl);
                    if (rc == 1) {
                        c.handshake = true;
                        c.want = EPOLLIN;
                    } else
                        error(rc);
                }
                if (!dead && c.handshake) {
                    // TLS buffers must use SSL_read/SSL_write, never raw readv/writev.
                    if (c.output.empty()) {
                        char buf[16384];
                        for (int batch = 0; batch < 16; batch++) {
                            int n = SSL_read(c.ssl, buf, sizeof buf);
                            if (n <= 0) {
                                error(n);
                                break;
                            }
                            c.active = std::chrono::steady_clock::now();
                            try {
                                for (auto &r : c.decoder.feed(buf, n)) {
                                    if (!r.is_object() || !r.contains("id") ||
                                        !r["id"].is_number_unsigned() || !r.contains("op") ||
                                        !r["op"].is_string() || c.requests.size() >= 32)
                                        throw std::runtime_error("Invalid or excessive requests");
                                    c.requests.push_back(std::move(r));
                                }
                            } catch (...) {
                                dead = true;
                                break;
                            }
                            if (!SSL_pending(c.ssl))
                                break;
                        }
                    }
                    if (!dead && !c.output.empty()) {
                        int n =
                            SSL_write(c.ssl, c.output.data(), static_cast<int>(c.output.size()));
                        if (n > 0) {
                            c.output.erase(0, n);
                            c.active = std::chrono::steady_clock::now();
                            c.want = c.output.empty() ? EPOLLIN : EPOLLOUT;
                        } else
                            error(n);
                    }
                }
                if (dead) {
                    clients.erase(it);
                    continue;
                }
                watch(fd, c.want, EPOLL_CTL_MOD);
            }
            for (auto it = clients.begin(); it != clients.end();) {
                auto &c = *it->second;
                if (std::chrono::steady_clock::now() - c.active > std::chrono::minutes(5)) {
                    it = clients.erase(it);
                    continue;
                }
                if (c.handshake && !c.busy && !c.requests.empty() && c.output.empty()) {
                    Json r = c.requests.front();
                    int fd = c.fd;
                    auto gen = c.generation;
                    if (pool.submit([&, r, fd, gen] {
                            Json reply = {{"id", r.value("id", Json())}, {"ok", true}};
                            try {
                                reply["data"] = dispatch(r, std::to_string(fd));
                            } catch (const std::exception &e) {
                                reply["ok"] = false;
                                reply["error"] = "Request failed; check input or session";
                                spdlog::warn("Request failed: {}", e.what());
                            }
                            std::string output;
                            try {
                                output = ldm::frame(reply);
                            } catch (...) {
                                output = ldm::frame({{"id", r.value("id", Json())},
                                                     {"ok", false},
                                                     {"error", "Response exceeds size limit"}});
                            }
                            {
                                std::lock_guard lock(mutex);
                                done.push_back({fd, gen, std::move(output)});
                            }
                            uint64_t one = 1;
                            auto ignored = write(wake, &one, sizeof one);
                            (void)ignored;
                        })) {
                        c.busy = true;
                        c.requests.pop_front();
                    }
                }
                ++it;
            }
        }
    } // Join workers before destroying completion queue/eventfd.
    clients.clear();
    close(listener);
    close(wake);
    close(ep);
    SSL_CTX_free(ctx);
}
