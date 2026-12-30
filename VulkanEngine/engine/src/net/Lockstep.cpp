#include "Lockstep.hpp"

#include "Protocol.hpp"

#include <arpa/inet.h>
#include <sys/socket.h>

#include <cerrno>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace vke::net {
namespace {

constexpr uint32_t kSubnet = 0x0A000001; // 10.0.0.1

bool transfer(int fd, char* data, size_t size, bool writing) {
    while (size) {
        const ssize_t n = writing ? ::send(fd, data, size, MSG_NOSIGNAL) : ::recv(fd, data, size, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n;
        size -= size_t(n);
    }
    return true;
}

} // namespace

bool writeFrame(int fd, const Frame& frame) {
    Writer w;
    w.u32(0); // the size, filled in below
    w.u8(frame.kind);
    w.u32(uint32_t(frame.text.size()));
    w.raw(frame.text.data(), frame.text.size());
    w.u32(uint32_t(frame.packets.size()));
    for (const Packet& p : frame.packets) {
        for (const NetAddress& a : {p.from, p.to}) {
            w.u32(a.ip);
            w.u16(a.port);
        }
        w.u32(uint32_t(p.data.size()));
        w.raw(p.data.data(), p.data.size());
    }
    Writer size;
    size.u32(uint32_t(w.buf.size() - 4));
    w.buf.replace(0, 4, size.buf);
    return transfer(fd, w.buf.data(), w.buf.size(), true);
}

bool readFrame(int fd, Frame& frame) {
    char head[4];
    if (!transfer(fd, head, sizeof(head), false)) return false;
    std::string body(Reader(head, sizeof(head)).u32(), '\0');
    if (!transfer(fd, body.data(), body.size(), false)) return false;
    Reader r(body.data(), body.size());
    auto text = [&] {
        const uint32_t size = r.u32();
        if (!r.need(size)) return std::string();
        std::string out(reinterpret_cast<const char*>(r.p + r.off), size);
        r.off += size;
        return out;
    };
    frame.kind = Frame::Kind(r.u8());
    frame.text = text();
    frame.packets.clear();
    for (uint32_t count = r.u32(); count && r.ok; --count) {
        Packet p;
        for (NetAddress* a : {&p.from, &p.to}) {
            a->ip = r.u32();
            a->port = r.u16();
        }
        p.data = text();
        frame.packets.push_back(std::move(p));
    }
    return r.ok;
}

uint32_t playerAddress(int player) { return htonl(kSubnet + uint32_t(player)); }

int playerAt(uint32_t ip) {
    const uint32_t index = ntohl(ip) - kSubnet;
    return index < 8 ? int(index) : -1;
}

// ---------------------------------------------------------------------- wire

Wire::Wire(int players, double delay, double loss, uint32_t seed)
    : players_(players), delay_(int(std::lround(delay * 60 / 1000))),
      loss_(uint32_t(loss / 100 * UINT32_MAX)), random_(seed) {}

void Wire::send(Packet packet) {
    for (int player = 0; player < players_; ++player) {
        const bool everyone = packet.to.ip == INADDR_BROADCAST && packet.from.ip != playerAddress(player);
        if (!everyone && packet.to.ip != playerAddress(player)) continue;
        if (loss_ && random_() <= loss_) continue;
        Packet copy = packet;
        copy.to.ip = playerAddress(player);
        flying_.push_back({tick_ + delay_, std::move(copy)});
    }
}

std::vector<std::vector<Packet>> Wire::step() {
    std::vector<std::vector<Packet>> arrived(static_cast<size_t>(players_));
    for (; !flying_.empty() && flying_.front().tick <= tick_; flying_.pop_front()) {
        Packet& p = flying_.front().packet;
        arrived[size_t(playerAt(p.to.ip))].push_back(std::move(p));
    }
    ++tick_;
    return arrived;
}

// ------------------------------------------------------------------- players

Frame::Kind LockstepTransport::step(bool bodyEnded) {
    Frame frame;
    frame.kind = bodyEnded ? Frame::Done : Frame::Step;
    frame.packets = std::exchange(sent_, {});
    if (socket_ >= 0) {
        if (!writeFrame(socket_, frame) || !readFrame(socket_, frame))
            throw std::runtime_error("The test runner is gone");
        for (Packet& p : frame.packets)
            if (!cut_ && p.to.port == port_) arrived_.push_back(std::move(p));
    }
    ++ticks_;
    return frame.kind;
}

void LockstepTransport::fail(const std::string& why) {
    if (socket_ >= 0) writeFrame(socket_, {Frame::Failed, why, {}});
}

bool LockstepTransport::open(bool host) {
    // As with UDP, a player who comes back has another port.
    port_ = htons(uint16_t(host ? kGamePortFirst : 50000 + opened_++));
    cut_ = false;
    arrived_.clear();
    return true;
}

void LockstepTransport::send(const NetAddress& to, const std::string& packet) {
    if (isOpen() && !cut_) sent_.push_back({{playerAddress(player_), port_}, to, packet});
}

void LockstepTransport::broadcast(const std::string& packet) {
    send({INADDR_BROADCAST, htons(kGamePortFirst)}, packet);
}

bool LockstepTransport::receive(NetAddress& from, std::string& packet) {
    if (arrived_.empty()) return false;
    from = arrived_.front().from;
    packet = std::move(arrived_.front().data);
    arrived_.pop_front();
    return true;
}

bool LockstepTransport::resolve(const std::string& name, uint16_t, NetAddress& out) {
    out = {playerAddress(0), htons(kGamePortFirst)};
    return !name.empty();
}

} // namespace vke::net
