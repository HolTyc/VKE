#pragma once

// Wire protocol shared by vke::Network (engine/src/net/Network.cpp) and the
// vke-rendezvous introduction server (tools/rendezvous). Everything is UDP;
// packets start with a 4-byte header: 'V' 'K' <version> <type>. All fields
// little-endian. Strings are u8-length-prefixed (max 255 bytes).

#include <cstdint>
#include <cstring>
#include <string>

namespace vke::net {

constexpr uint8_t  kMagic0  = 'V';
constexpr uint8_t  kMagic1  = 'K';
constexpr uint8_t  kVersion = 2;

// Hosts bind the first free port of this range so LAN discovery broadcasts
// know where to knock. Clients bind an ephemeral port.
constexpr uint16_t kGamePortFirst  = 47777;
constexpr int      kGamePortCount  = 10;
constexpr uint16_t kRendezvousPort = 47800;
constexpr size_t   kMaxPacket      = 1200; // stay under typical MTU

enum PacketType : uint8_t {
    // game <-> game
    Discover = 0,   // client bcast -> hosts        {pin u32}
    DiscoverReply,  // host -> client               {pin u32}
    Join,           // client -> host               {pin u32 (0 = direct), name str8}
    Welcome,        // host -> client               {peerId u8}
    Deny,           // host -> client               {reason u8}
    Reliable,       // either                       {seq u16, srcPeer u8, more u8, inner...}
                    //                               (more = continued in the next packet)
    Ack,            // either                       {highestDeliveredSeq u16}
    State,          // either                       {srcPeer u8, tick u16, count u8,
                    //                               count * {netId u32, pos 3f, rot 3f, scale 3f}}
    Ping,           // either                       {senderMs u32}
    Pong,           // either                       {echoedMs u32}
    UserUnreliable, // either                       {srcPeer u8, channel u8, toPeer u8, len u16, bytes}
    Bye,            // either                       {}

    // game <-> rendezvous server, plus peer <-> peer hole punching
    Register = 20,  // host -> server               {pin u32}
    RegisterOk,     // server -> host               {taken u8 (1 = pin owned by someone else)}
    Lookup,         // client -> server             {pin u32}
    PeerInfo,       // server -> host & client      {ip u32 (network order), port u16 (network order)}
    LookupFail,     // server -> client             {pin u32}
    Punch,          // peer -> peer                 {pin u32}
};

enum DenyReason : uint8_t { DenyBadPin = 1, DenyFull = 2, DenyVersion = 3 };

// Messages carried inside a Reliable packet.
enum InnerType : uint8_t {
    InSpawn = 1,   // {netId u32, owner u8, placed u8, pos 3f, rot 3f, scale 3f, scene JSON}
    InDespawn,     // {netId u32}
    InUser,        // {channel u8, toPeer u8, bytes}
    InPeerJoined,  // {peerId u8}
    InPeerLeft,    // {peerId u8}
    InSync,        // {netId u32, count * {key str8, value}}: script values, see Network.cpp
    InRequest,     // {toPeer u8, entity u64, bytes}
    InScene,       // {path}: the host plays this scene now, what follows is in it
    InReady,       // {}: everything the scene has was announced
};

// ------------------------------------------------- little-endian byte streams

struct Writer {
    std::string buf;
    void u8(uint8_t v)   { buf.push_back(char(v)); }
    void u16(uint16_t v) { u8(uint8_t(v)); u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); }
    void u64(uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v >> 32)); }
    void f32(float v) {
        uint32_t bits;
        std::memcpy(&bits, &v, 4);
        u32(bits);
    }
    void str8(const std::string& s) {
        const uint8_t n = uint8_t(s.size() > 255 ? 255 : s.size());
        u8(n);
        buf.append(s.data(), n);
    }
    void raw(const void* p, size_t n) { buf.append(static_cast<const char*>(p), n); }
};

struct Reader {
    const uint8_t* p;
    size_t n, off = 0;
    bool ok = true;

    Reader(const void* data, size_t size) : p(static_cast<const uint8_t*>(data)), n(size) {}

    bool need(size_t k) {
        if (off + k > n) ok = false;
        return ok;
    }
    uint8_t u8() { return need(1) ? p[off++] : 0; }
    uint16_t u16() {
        if (!need(2)) return 0;
        uint16_t v = uint16_t(p[off] | (p[off + 1] << 8));
        off += 2;
        return v;
    }
    uint32_t u32() {
        const uint32_t lo = u16(), hi = u16();
        return lo | (hi << 16);
    }
    uint64_t u64() {
        const uint64_t lo = u32();
        return lo | (uint64_t(u32()) << 32);
    }
    float f32() {
        const uint32_t bits = u32();
        float v;
        std::memcpy(&v, &bits, 4);
        return v;
    }
    std::string str8() {
        const uint8_t k = u8();
        if (!need(k)) return {};
        std::string s(reinterpret_cast<const char*>(p + off), k);
        off += k;
        return s;
    }
    size_t remaining() const { return ok ? n - off : 0; }
    std::string rest() { return {reinterpret_cast<const char*>(p + off), remaining()}; }
};

inline Writer packet(PacketType t) {
    Writer w;
    w.u8(kMagic0);
    w.u8(kMagic1);
    w.u8(kVersion);
    w.u8(uint8_t(t));
    return w;
}

// Validates the header and returns the packet type, or -1 for foreign/old
// packets. Leaves the reader positioned at the payload.
inline int parseHeader(Reader& r) {
    if (r.u8() != kMagic0 || r.u8() != kMagic1) return -1;
    if (r.u8() != kVersion) return -1;
    const uint8_t t = r.u8();
    return r.ok ? int(t) : -1;
}

} // namespace vke::net
