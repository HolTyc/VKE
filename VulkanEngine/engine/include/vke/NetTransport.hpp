#pragma once

// What Network needs from the outside: a clock and a way to send datagrams.
// Games use UDP and the real clock. Playtests replace both, so that several
// players run in step and every run gives the same result.

#include <cstdint>
#include <memory>
#include <string>

namespace vke {

// ip and port are kept in network byte order.
struct NetAddress {
    uint32_t ip = 0;
    uint16_t port = 0;

    bool operator==(const NetAddress&) const = default;
    bool valid() const { return port != 0; }
    uint64_t key() const { return (uint64_t(ip) << 16) | port; }
    std::string str() const; // "1.2.3.4:47777"
};

class NetTransport {
public:
    virtual ~NetTransport() = default;

    virtual double now() const = 0; // seconds, well above zero from the start
    virtual uint32_t newPin() = 0;  // 0 to 999999

    // A host listens where players on the same network look for it.
    virtual bool open(bool host) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    // Packets may be lost, repeated or change their order.
    virtual void send(const NetAddress& to, const std::string& packet) = 0;
    virtual void broadcast(const std::string& packet) = 0; // to every host nearby
    virtual bool receive(NetAddress& from, std::string& packet) = 0; // false = nothing left

    // "host[:port]" to an address. May block, so call it on user actions only.
    virtual bool resolve(const std::string& name, uint16_t defaultPort, NetAddress& out) = 0;
};

std::unique_ptr<NetTransport> udpTransport();

} // namespace vke
