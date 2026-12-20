// vke-rendezvous — the tiny introduction server that makes internet PINs work.
//
// Run it on any machine that is reachable from the internet (a cheap VPS, a
// port-forwarded home server):
//
//     ./vke-rendezvous [port]          # default 47800, UDP
//
// and point the game at it on both PCs:
//
//     VKE_RENDEZVOUS=your.server.com ./mygame     (or Network::setRendezvous)
//
// What it does: hosts Register their PIN every 10 s (the mapping expires
// after 30 s of silence); a joining client Lookups a PIN and the server tells
// *both* sides the other's public address (PeerInfo), which lets them UDP
// hole punch and talk directly. No game traffic ever flows through here —
// each session costs this server a handful of tiny packets.
//
// Build: part of the normal engine build (see tools/rendezvous/CMakeLists.txt),
// or standalone with just
//     g++ -std=c++20 -O2 -I engine/src/net tools/rendezvous/main.cpp -o vke-rendezvous

#include "Protocol.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

using namespace vke::net;

namespace {

double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

struct HostEntry {
    sockaddr_in addr{};
    double lastSeen = 0.0;
};

std::string addrStr(const sockaddr_in& sa) {
    char b[32];
    std::snprintf(b, sizeof(b), "%s:%u", inet_ntoa(sa.sin_addr), unsigned(ntohs(sa.sin_port)));
    return b;
}

bool sameAddr(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

void sendPkt(int fd, const sockaddr_in& to, const std::string& pkt) {
    sendto(fd, pkt.data(), pkt.size(), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
}

// The raw network-order address bytes round-trip through the writer untouched;
// vke::Network feeds them straight back into a sockaddr_in.
std::string peerInfoPacket(const sockaddr_in& of) {
    Writer w = packet(PeerInfo);
    w.u32(of.sin_addr.s_addr);
    w.u16(of.sin_port);
    return std::move(w.buf);
}

} // namespace

int main(int argc, char** argv) {
    uint16_t port = kRendezvousPort;
    if (argc >= 2) {
        const long p = std::strtol(argv[1], nullptr, 10);
        if (p <= 0 || p > 65535) {
            std::fprintf(stderr, "usage: %s [udp-port]\n", argv[0]);
            return 1;
        }
        port = uint16_t(p);
    }

    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        std::perror("socket");
        return 1;
    }
    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
        std::perror("bind");
        return 1;
    }
    timeval tv{1, 0}; // wake up once a second so the expiry sweep always runs
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::printf("vke-rendezvous listening on UDP %u\n", unsigned(port));
    std::fflush(stdout);

    std::unordered_map<uint32_t, HostEntry> hosts; // pin -> host endpoint
    double lastSweep = nowSec();

    for (;;) {
        uint8_t buf[512];
        sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        const ssize_t n =
            recvfrom(fd, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
        const double now = nowSec();

        // Expire hosts that stopped sending keepalives.
        if (now - lastSweep > 5.0) {
            for (auto it = hosts.begin(); it != hosts.end();) {
                if (now - it->second.lastSeen > 30.0) {
                    std::printf("expired PIN %06u (%s)\n", it->first, addrStr(it->second.addr).c_str());
                    it = hosts.erase(it);
                } else {
                    ++it;
                }
            }
            lastSweep = now;
            std::fflush(stdout);
        }

        if (n <= 0) continue;
        Reader r(buf, size_t(n));
        const int type = parseHeader(r);
        if (type < 0) continue;

        switch (type) {
            case Register: {
                const uint32_t pin = r.u32();
                if (!r.ok || pin > 999999) break;
                HostEntry& e = hosts[pin];
                const bool taken = e.lastSeen != 0.0 && !sameAddr(e.addr, from) &&
                                   now - e.lastSeen < 30.0;
                Writer w = packet(RegisterOk);
                w.u8(taken ? 1 : 0);
                sendPkt(fd, from, w.buf);
                if (taken) break; // keep the current owner
                if (e.lastSeen == 0.0)
                    std::printf("PIN %06u -> %s\n", pin, addrStr(from).c_str());
                e.addr = from;
                e.lastSeen = now;
                break;
            }
            case Lookup: {
                const uint32_t pin = r.u32();
                if (!r.ok) break;
                auto it = hosts.find(pin);
                if (it == hosts.end() || nowSec() - it->second.lastSeen > 30.0) {
                    Writer w = packet(LookupFail);
                    w.u32(pin);
                    sendPkt(fd, from, w.buf);
                    break;
                }
                // Introduce both sides to each other; they hole punch from here.
                sendPkt(fd, from, peerInfoPacket(it->second.addr));
                sendPkt(fd, it->second.addr, peerInfoPacket(from));
                std::printf("introduced %s <-> %s (PIN %06u)\n", addrStr(from).c_str(),
                            addrStr(it->second.addr).c_str(), pin);
                std::fflush(stdout);
                break;
            }
            default: break; // anything else is not for us
        }
    }
}
