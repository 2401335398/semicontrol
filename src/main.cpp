#include "scheduler.hpp"
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include "config.hpp"
#include "logger.hpp"
#include <filesystem>
#include <cstdlib>
namespace {
volatile std::sig_atomic_t stop_requested = 0;
void signal_handler(int) { stop_requested = 1; }
constexpr std::size_t MaxLine = 4096, MaxOutput = 65536, MaxClients = 64;
// File descriptor ownership: close exactly once, even on exceptions.
class Fd {
    int fd_;
public:
    explicit Fd(int fd) : fd_(fd) { if (fd < 0) throw std::runtime_error(std::strerror(errno)); }
    ~Fd() { ::close(fd_); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return fd_; }
};
struct Client {
    explicit Client(int fd) : socket(fd) {}
    Fd socket;
    std::string input, output;
    bool eof = false;
};
void control(int ep, int operation, int fd, std::uint32_t events) {
    epoll_event event{};
    event.events = events;
    event.data.fd = fd;
    if (epoll_ctl(ep, operation, fd, &event) < 0) throw std::runtime_error(std::strerror(errno));
}
bool read_client(Client& c, semi::Scheduler& scheduler) {
    char buffer[4096];
    // Bound work per readiness event to avoid starving other clients.
    for (int round = 0; round < 16; ++round) {
        auto n = recv(c.socket.get(), buffer, sizeof(buffer), 0);
        if (n == 0) { c.eof = true; return true; }
        if (n < 0) {
            if (errno == EINTR) continue;
            return errno == EAGAIN || errno == EWOULDBLOCK;
        }
        c.input.append(buffer, static_cast<std::size_t>(n));
        for (;;) {
            auto pos = c.input.find('\n');
            if (pos == std::string::npos) break;
            if (pos > MaxLine) return false;
            auto line = c.input.substr(0, pos);
            c.input.erase(0, pos + 1);
            c.output += scheduler.execute(line) + '\n';
            if (c.output.size() > MaxOutput) return false;
        }
        if (c.input.size() > MaxLine) return false;
    }
    return true;
}
bool write_client(Client& c) {
    while (!c.output.empty()) {
        auto n = send(c.socket.get(), c.output.data(), c.output.size(), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return errno == EAGAIN || errno == EWOULDBLOCK;
        }
        if (n == 0) return false;
        c.output.erase(0, static_cast<std::size_t>(n));
    }
    return true;
}
int integer(const char* value, int min, int max) {
    std::size_t end = 0;
    int n = std::stoi(value, &end);
    if (value[end] != '\0' || n < min || n > max) throw std::invalid_argument("argument out of range");
    return n;
}
}
int main(int argc, char** argv) {
    try {
        if (argc > 5) throw std::invalid_argument("usage: semicontrol [port [workers [queue_capacity [delay_ms]]]]");
       
       
        semi::Config cfg;

        // 自动创建日志目录
        std::filesystem::create_directories("logs");

        // 创建日志对象
        semi::Logger logger("logs/semicontrol.log");

        
        

        if (argc > 1 &&
            std::string(argv[1]) == "--config") {

            if (argc != 3)
                throw std::invalid_argument(
                    "usage: semicontrol --config FILE"
                );

            cfg = semi::load_config(argv[2]);

        } else {

            // 保留原有命令行启动方式
            if (argc > 5)
                throw std::invalid_argument(
                    "usage: semicontrol [port [workers "
                    "[queue_capacity [delay_ms]]]]"
                );

            if (argc > 1)
                cfg.port = integer(argv[1], 0, 65535);

            if (argc > 2)
                cfg.workers = integer(argv[2], 1, 16);

            if (argc > 3)
                cfg.queue_capacity = integer(argv[3], 1, 64);

            if (argc > 4)
                cfg.delay_ms = integer(argv[4], 0, 10000);
        }


        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);

    const char* env_port =
    std::getenv("SEMICONTROL_R1_PORT");

    const char* env_interlock =
    std::getenv("SEMICONTROL_INTERLOCK");

    const bool interlock_enabled =
        env_interlock != nullptr &&
        std::string(env_interlock) == "1";

    const std::string r1_port =
    env_port ? env_port : "";

        semi::Scheduler scheduler(
        cfg.robots,
        cfg.workers,
        cfg.queue_capacity,
        cfg.delay_ms,
        logger,
        r1_port,
        interlock_enabled
    );


        Fd listener(socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
        int yes = 1;
        if (setsockopt(listener.get(), SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0) throw std::runtime_error(std::strerror(errno));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // local demo only

        addr.sin_port = htons(
            static_cast<std::uint16_t>(cfg.port)
        );

        if (bind(listener.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0 || listen(listener.get(), 64) < 0) throw std::runtime_error(std::strerror(errno));
        socklen_t size = sizeof(addr);
        if (getsockname(listener.get(), reinterpret_cast<sockaddr*>(&addr), &size) < 0) throw std::runtime_error(std::strerror(errno));
        Fd ep(epoll_create1(EPOLL_CLOEXEC));
        control(ep.get(), EPOLL_CTL_ADD, listener.get(), EPOLLIN);
        std::map<int, std::unique_ptr<Client>> clients;
        
        logger.info(
            "Server ready on port "
            + std::to_string(ntohs(addr.sin_port))
        );

        std::cout << "READY 127.0.0.1:" << ntohs(addr.sin_port) << std::endl;
        epoll_event events[32];
        while (!stop_requested) {
            int count = epoll_wait(ep.get(), events, 32, 200);
            if (count < 0) { if (errno == EINTR) continue; throw std::runtime_error(std::strerror(errno)); }
            // Handle existing connections before accepting new ones: avoid fd reuse within a batch.
            for (int i = 0; i < count; ++i) {
                const auto fd = events[i].data.fd;
                if (fd == listener.get()) continue;
                auto it = clients.find(fd);
                if (it == clients.end()) continue;
                auto& c = *it->second;
                const auto flags = events[i].events;
                bool ok = !(flags & EPOLLERR);
                if (ok && (flags & (EPOLLIN | EPOLLRDHUP | EPOLLHUP))) ok = read_client(c, scheduler);
                if (ok && !c.output.empty()) ok = write_client(c);
                if (!ok || (c.eof && c.output.empty()) || (flags & EPOLLHUP)) { clients.erase(it); continue; }
                std::uint32_t interest = c.eof ? 0u : static_cast<std::uint32_t>(EPOLLIN | EPOLLRDHUP);
                if (!c.output.empty()) interest |= EPOLLOUT;
                control(ep.get(), EPOLL_CTL_MOD, fd, interest);
            }
            for (int i = 0; i < count; ++i) {
                if (events[i].data.fd != listener.get()) continue;
                for (int j = 0; j < 64; ++j) {
                    int fd = accept4(listener.get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                    if (fd < 0) { if (errno == EINTR) continue; break; }
                    // Take ownership before further operations.
                    auto client = std::make_unique<Client>(fd);
                    if (clients.size() >= MaxClients) continue;
                    control(ep.get(), EPOLL_CTL_ADD, fd, EPOLLIN | EPOLLRDHUP);
                    clients.emplace(fd, std::move(client));
                }
            }
        }
        
        logger.info(
            "Shutdown requested; draining admitted tasks"
        );

        std::cout << "STOP: draining admitted tasks" << std::endl;
        return 0;
    } catch (const std::exception& e) { std::cerr << "ERROR: " << e.what() << '\n'; return 1; }
}
