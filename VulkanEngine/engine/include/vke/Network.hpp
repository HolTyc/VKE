#pragma once

// Peer-to-peer multiplayer: one player hosts (their PC is the server), the
// others join with a 6-digit PIN. A PIN resolves to the host three ways:
//
//   - LAN: UDP broadcast discovery — same network, zero configuration.
//   - Internet: a rendezvous server (build/vke-rendezvous — a tiny binary you
//     run on any publicly reachable machine; point the engine at it with
//     setRendezvous() or $VKE_RENDEZVOUS) maps the PIN to the host's public
//     address and introduces the peers with UDP hole punching. Game traffic
//     stays directly peer-to-peer; the server only performs introductions.
//   - Direct: join("ip:port") to a port-forwarded host — no server, no PIN.
//
// Replication: an entity with a NetworkComponent exists for every player. It
// moves on the computer that owns it, the others see it follow (20 updates
// per second, smoothed). Values marked with VKE_SYNC follow in the same way,
// and players who join later get everything as it is by then.
//
//   - Spawned while playing, it belongs to the player who spawned it: put the
//     component into a prefab and call Script::spawn.
//   - Part of the scene file, it belongs to the host.
//   - Script::mine() tells whether to decide or only to show, and
//     Script::request() asks the owner. Only the host changes the scene.
//
// Topology is a star: clients exchange packets with the host only and the
// host relays — "peer-to-peer" in the sense that the host is a player's PC,
// not a dedicated server. Up to 8 players. Little-endian peers assumed.
// Networked games should run in RenderMode::Continuous (OnDemand blocks on
// window events and starves the socket pump).

#include "Components.hpp"
#include "NetTransport.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vke {

class Entity;
class Scene;
class Renderer3D;

// Makes an entity exist for every player. Leave all but lerpRate alone.
//
// A prefab is spawned from its file with the current values of its components
// and scripts. An entity made in code has only its name, mesh and sprite, so
// set those up *before* adding the component. Copies on other computers are
// marked remote. Their rigid bodies are kinematic and their cameras are off.
// Only the owner may destroy the entity, which removes it everywhere.
struct NetworkComponent : Component {
    uint32_t netId  = 0;     // 0 = not announced yet (assigned by the engine)
    uint8_t  owner  = 0;     // peer id of the authoritative peer
    bool     remote = false; // true on replicas created by the network
    float    lerpRate = 12.0f; // remote smoothing (higher = snappier, <= 0 = teleport)
    bool     placed = false; // from the scene file, so it belongs to the host
};

// What a script asked the owner of an entity for, see Script::request.
struct NetRequest {
    uint8_t player;  // who asked
    uint64_t entity; // uuid
    std::string what;
};

enum class NetState : uint8_t {
    Idle,       // no session
    Hosting,    // this PC is the server-player; pin() is valid
    Searching,  // join(): looking for the host (LAN broadcast / rendezvous)
    Connecting, // host found, handshake in flight
    Connected,  // in a session as a client
    Failed      // last join attempt failed; failReason() says why
};

class Network {
public:
    Network();
    ~Network();

    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;

    // ---- session -----------------------------------------------------------
    // Starts hosting: binds a UDP port, generates a fresh PIN, answers LAN
    // discovery and registers with the rendezvous server when one is
    // configured. Returns false only if no UDP port could be bound.
    bool host();

    // Joins "123456" (a PIN — tries the LAN first, then the rendezvous
    // server) or "host:port" / "1.2.3.4:47777" (direct, no PIN needed).
    // Non-blocking: watch state() or the callbacks below.
    void join(const std::string& pinOrAddress);

    // Ends the session (both roles). Remote replicas are despawned, local
    // entities keep living and are re-announced in the next session.
    void disconnect();

    // Rendezvous server "host[:port]" (default port 47800); empty string
    // disables internet PINs. Initialized from $VKE_RENDEZVOUS.
    void setRendezvous(const std::string& address);
    std::string rendezvous() const;

    // Replaces UDP and the real clock, see NetTransport.hpp. Ends the session.
    void setTransport(std::unique_ptr<NetTransport> transport);

    // ---- state -------------------------------------------------------------
    NetState state() const;
    bool inSession() const; // Hosting or Connected
    bool isHost() const;
    uint8_t peerId() const;              // 0 = host
    std::string pin() const;             // "123456" while hosting, else ""
    std::string failReason() const;      // valid in NetState::Failed
    std::vector<uint8_t> peers() const;  // other connected peers (host is 0)
    float rttMs(uint8_t peer) const;     // round-trip time; 0 if unknown

    // ---- messages ----------------------------------------------------------
    static constexpr uint8_t kAllPeers = 255;

    // Delivers data to onMessage on other peers. Reliable messages always
    // arrive, in order per sender; unreliable ones may drop (fresh-state
    // style data) and are limited to 1100 bytes. channel is free for the game (e.g. 0 = chat, 1 = hits).
    void send(uint8_t channel, const std::string& data, bool reliable = true,
              uint8_t toPeer = kAllPeers);

    // Set by a script, these last until its scene ends.
    std::function<void(uint8_t fromPeer, uint8_t channel, const std::string& data)> onMessage;
    std::function<void(uint8_t peerId)> onPeerJoined; // fires on every peer
    std::function<void(uint8_t peerId)> onPeerLeft;
    std::function<void()> onConnected;    // client only: handshake done
    std::function<void()> onDisconnected; // session ended (any reason)

    // Reaches the scripts of `target` on the computer that owns it, reliably.
    void request(Entity& target, const std::string& what);

    // ---- engine-internal ---------------------------------------------------
    // Pumps the socket and replication, once per frame.
    void update(Scene& scene, Renderer3D& renderer, float dt);
    // For GameRuntime: the scripts of a scene are about to start.
    void sceneLoaded(Scene& scene, const std::string& file);
    std::string takeScene(); // where the host has gone, "" = nowhere new
    std::vector<NetRequest> takeRequests();
    void clearCallbacks();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vke
