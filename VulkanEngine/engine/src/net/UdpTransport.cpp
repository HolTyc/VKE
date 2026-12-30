#include "vke/NetTransport.hpp"

#include "Protocol.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace vke {

using namespace net;

std::string NetAddress::str() const {
    in_addr a{};
    a.s_addr = ip;
    return std::string(inet_ntoa(a)) + ":" + std::to_string(ntohs(port));
}

namespace {

sockaddr_in socketAddress(uint32_t ip, uint16_t port) {
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = ip;
    sa.sin_port = port;
    return sa;
}

class UdpTransport final : public NetTransport {
public:
    ~UdpTransport() override { close(); }

    double now() const override {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }
    uint32_t newPin() override { return std::random_device{}() % 1000000u; }

    bool open(bool host) override {
        close();
        fd_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (fd_ < 0) return false;
        const int on = 1;
        setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
        if (host) {
            for (int i = 0; i < kGamePortCount; ++i)
                if (bind(uint16_t(kGamePortFirst + i))) {
                    std::fprintf(stderr, "[net] listening on UDP port %d\n", kGamePortFirst + i);
                    return true;
                }
            std::fprintf(stderr, "[net] all discovery ports busy - hosting anyway, LAN PIN discovery "
                                 "will not find this host (rendezvous/direct join still work)\n");
        }
        if (bind(0)) return true;
        close();
        return false;
    }

    void close() override {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
    }
    bool isOpen() const override { return fd_ >= 0; }

    void send(const NetAddress& to, const std::string& packet) override {
        if (fd_ < 0 || !to.valid()) return;
        const sockaddr_in sa = socketAddress(to.ip, to.port);
        ::sendto(fd_, packet.data(), packet.size(), 0, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
    }

    // To every interface's broadcast address across the whole well-known host
    // port range.
    void broadcast(const std::string& packet) override {
        std::vector<uint32_t> dests = {INADDR_BROADCAST};
        ifaddrs* ifs = nullptr;
        if (getifaddrs(&ifs) == 0) {
            for (ifaddrs* i = ifs; i; i = i->ifa_next) {
                if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
                if (!(i->ifa_flags & IFF_BROADCAST) || !i->ifa_broadaddr) continue;
                const uint32_t b = reinterpret_cast<sockaddr_in*>(i->ifa_broadaddr)->sin_addr.s_addr;
                if (std::find(dests.begin(), dests.end(), b) == dests.end()) dests.push_back(b);
            }
            freeifaddrs(ifs);
        }
        for (const uint32_t ip : dests)
            for (int p = 0; p < kGamePortCount; ++p) send({ip, htons(uint16_t(kGamePortFirst + p))}, packet);
    }

    bool receive(NetAddress& from, std::string& packet) override {
        if (fd_ < 0) return false;
        sockaddr_in sa{};
        socklen_t size = sizeof(sa);
        packet.resize(2048);
        const ssize_t k = recvfrom(fd_, packet.data(), packet.size(), 0, reinterpret_cast<sockaddr*>(&sa), &size);
        if (k <= 0) return false;
        packet.resize(size_t(k));
        from = {sa.sin_addr.s_addr, sa.sin_port};
        return true;
    }

    bool resolve(const std::string& name, uint16_t defaultPort, NetAddress& out) override {
        std::string host = name;
        uint16_t port = defaultPort;
        if (const size_t c = name.rfind(':'); c != std::string::npos) {
            host = name.substr(0, c);
            const long p = std::strtol(name.c_str() + c + 1, nullptr, 10);
            if (p <= 0 || p > 65535) return false;
            port = uint16_t(p);
        }
        if (host.empty()) return false;

        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
        out = {reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr, htons(port)};
        freeaddrinfo(res);
        return true;
    }

private:
    bool bind(uint16_t port) {
        const sockaddr_in sa = socketAddress(INADDR_ANY, htons(port));
        return ::bind(fd_, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa)) == 0;
    }

    int fd_ = -1;
};

} // namespace

std::unique_ptr<NetTransport> udpTransport() { return std::make_unique<UdpTransport>(); }

} // namespace vke
