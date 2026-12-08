#include "shared/protocol/frame.hpp"
#include <atomic>
#include <chrono>
#include <iostream>
#include <netdb.h>
#include <openssl/ssl.h>
#include <thread>
#include <unistd.h>
// Usage: ldm-load host port ca.pem username clients iterations
// Password comes from LDM_LOAD_PASSWORD, not command-line arguments.
int main(int argc, char **argv) {
    if (argc != 7 || !getenv("LDM_LOAD_PASSWORD")) {
        std::cerr << "Usage: LDM_LOAD_PASSWORD=... ldm-load host port ca.pem username clients "
                     "iterations\n";
        return 2;
    }
    int clients = std::stoi(argv[5]), iterations = std::stoi(argv[6]);
    if (clients < 1 || clients > 1000 || iterations < 1)
        return 2;
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    if (SSL_CTX_load_verify_locations(ctx, argv[3], nullptr) != 1)
        return 2;
    std::atomic<int> success = 0, failed = 0;
    std::vector<std::thread> workers;
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < clients; i++)
        workers.emplace_back([&] {
            int fd = -1;
            SSL *ssl = nullptr;
            addrinfo *addresses = nullptr;
            try {
                addrinfo hints{};
                hints.ai_socktype = SOCK_STREAM;
                if (getaddrinfo(argv[1], argv[2], &hints, &addresses))
                    throw std::runtime_error("DNS");
                for (auto p = addresses; p; p = p->ai_next) {
                    fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
                    timeval timeout{30, 0};
                    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
                    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
                    if (connect(fd, p->ai_addr, p->ai_addrlen) == 0)
                        break;
                    close(fd);
                    fd = -1;
                }
                freeaddrinfo(addresses);
                addresses = nullptr;
                if (fd < 0)
                    throw std::runtime_error("Connect");
                ssl = SSL_new(ctx);
                SSL_set_fd(ssl, fd);
                SSL_set_tlsext_host_name(ssl, argv[1]);
                SSL_set1_host(ssl, argv[1]);
                if (SSL_connect(ssl) != 1)
                    throw std::runtime_error("TLS");
                ldm::Decoder decoder;
                int seq = 0;
                std::string token;
                auto call = [&](std::string op, ldm::Json data) {
                    auto packet =
                        ldm::frame({{"id", ++seq}, {"op", op}, {"token", token}, {"data", data}});
                    std::size_t offset = 0;
                    while (offset < packet.size()) {
                        auto n = SSL_write(ssl, packet.data() + offset, packet.size() - offset);
                        if (n <= 0)
                            throw std::runtime_error("Write");
                        offset += n;
                    }
                    char bytes[8192];
                    for (;;) {
                        int n = SSL_read(ssl, bytes, sizeof bytes);
                        if (n <= 0)
                            throw std::runtime_error("Read");
                        auto replies = decoder.feed(bytes, n);
                        if (!replies.empty()) {
                            auto reply = replies[0];
                            if (!reply.at("ok").get<bool>())
                                throw std::runtime_error("Request");
                            return reply["data"];
                        }
                    }
                };
                token = call("login",
                             {{"username", argv[4]}, {"password", getenv("LDM_LOAD_PASSWORD")}})
                            .at("token")
                            .get<std::string>();
                for (int n = 0; n < iterations; n++) {
                    call("profile", ldm::Json::object());
                    success++;
                }
                call("logout", ldm::Json::object());
            } catch (...) {
                failed++;
            }
            if (addresses)
                freeaddrinfo(addresses);
            SSL_free(ssl);
            if (fd >= 0)
                close(fd);
        });
    for (auto &thread : workers)
        thread.join();
    auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "requests=" << success << " failed_clients=" << failed << " seconds=" << seconds
              << " requests_per_second=" << success / seconds << '\n';
    SSL_CTX_free(ctx);
    return failed ? 1 : 0;
}
