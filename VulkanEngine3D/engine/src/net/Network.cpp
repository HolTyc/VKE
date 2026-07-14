#include "vke/Network.hpp"

#include "Protocol.hpp"
#include "vke/Mesh.hpp"
#include "vke/Renderer3D.hpp"
#include "vke/Scene.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vke {

using namespace net;

namespace {

// ---- tunables ---------------------------------------------------------------
constexpr double kResendEvery   = 0.15; // reliable retransmit interval
constexpr double kPingEvery     = 1.0;
constexpr double kPeerTimeout   = 6.0;  // silence -> peer considered gone
constexpr double kStateEvery    = 0.05; // 20 Hz transform replication
constexpr double kDiscoverEvery = 0.4;  // LAN broadcast interval while searching
constexpr double kLookupEvery   = 0.7;  // rendezvous lookup interval
constexpr double kLookupAfter   = 1.0;  // give the LAN a head start
constexpr double kPunchEvery    = 0.25;
constexpr double kPunchFor      = 4.0;  // how long the host punches a candidate
constexpr double kSearchTimeout = 8.0;
constexpr double kJoinEvery     = 0.4;
constexpr double kJoinTimeout   = 5.0;
constexpr double kRegisterEvery = 10.0; // rendezvous keepalive
constexpr int    kMaxPeersTotal = 8;    // host + 7 clients
constexpr int    kWindow        = 16;   // reliable packets in flight per link
constexpr int    kStatePerPkt   = 26;   // 26 * 40 B + header < kMaxPacket
constexpr float  kSnapDistance  = 8.0f; // remote moved this far -> teleport

double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

uint32_t nowMs32() { return uint32_t(nowSec() * 1000.0); }

int16_t seqDiff(uint16_t a, uint16_t b) { return int16_t(uint16_t(a - b)); }

struct SeqLess {
    bool operator()(uint16_t a, uint16_t b) const { return seqDiff(a, b) < 0; }
};

float angleLerp(float a, float b, float t) {
    float d = std::fmod(b - a, 360.0f);
    if (d > 180.0f) d -= 360.0f;
    if (d < -180.0f) d += 360.0f;
    return a + d * t;
}

void netLog(const std::string& msg) { std::fprintf(stderr, "[net] %s\n", msg.c_str()); }

// A UDP address. ip/port are kept in network byte order.
struct Endpoint {
    uint32_t ip = 0;
    uint16_t port = 0;

    bool operator==(const Endpoint&) const = default;
    bool valid() const { return port != 0; }
    uint64_t key() const { return (uint64_t(ip) << 16) | port; }

    sockaddr_in sockAddr() const {
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = ip;
        sa.sin_port = port;
        return sa;
    }
    static Endpoint of(const sockaddr_in& sa) { return {sa.sin_addr.s_addr, sa.sin_port}; }

    std::string str() const {
        in_addr a{};
        a.s_addr = ip;
        char b[32];
        std::snprintf(b, sizeof(b), "%s:%u", inet_ntoa(a), unsigned(ntohs(port)));
        return b;
    }
};

// Blocking IPv4 resolution ("host[:port]"). Only used on user actions
// (join / setRendezvous), never per frame.
bool resolve(const std::string& spec, uint16_t defaultPort, Endpoint& out) {
    std::string host = spec;
    uint16_t port = defaultPort;
    if (const size_t c = spec.rfind(':'); c != std::string::npos) {
        host = spec.substr(0, c);
        const long p = std::strtol(spec.c_str() + c + 1, nullptr, 10);
        if (p <= 0 || p > 65535) return false;
        port = uint16_t(p);
    }
    if (host.empty()) return false;

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
    out.ip = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
    out.port = htons(port);
    freeaddrinfo(res);
    return true;
}

} // namespace

// =============================================================== Network::Impl

struct Network::Impl {
    explicit Impl(Network* api) : net(api) {
        if (const char* env = std::getenv("VKE_RENDEZVOUS")) rendezvousSpec = env;
    }

    ~Impl() {
        sayBye();
        closeSocket();
    }

    Network* net; // for the public callback std::functions

    // ---- link: one reliable connection (host keeps one per client) ---------
    struct Link {
        Endpoint addr;
        uint8_t peer = 0;

        struct Out {
            uint16_t seq;
            std::string pkt;   // full datagram, ready to resend
            double lastSend = 0.0;
        };
        uint16_t sendSeq = 0;                          // next outgoing seq
        std::deque<Out> out;                           // front kWindow are in flight
        uint16_t recvNext = 0;                         // next expected incoming seq
        std::map<uint16_t, std::string, SeqLess> ahead; // out-of-order inner payloads

        double lastRecv = 0.0, lastPing = 0.0;
        float rttMs = 0.0f;
    };

    // ---- one replicated object ----------------------------------------------
    struct NetObject {
        uint32_t netId = 0;
        uint8_t owner = 0;
        uint32_t entityId = 0;
        std::string name, meshSource, shader;
        glm::vec4 albedo{1.0f};
        float shininess = 32.0f, specular = 0.5f, uvScale = 1.0f;
        glm::vec3 emissive{0.0f};
        float emissiveIntensity = 1.0f, normalStrength = 1.0f;
        // texture slots travel as their load paths ("" = unset / procedural)
        std::string albedoTex, normalTex, specularTex, emissiveTex;
        // interpolation targets on non-owning peers
        bool hasTarget = false, anyState = false;
        glm::vec3 tPos{0.0f}, tRot{0.0f}, tScale{1.0f};
        uint16_t lastTick = 0;
    };

    // ---- state ---------------------------------------------------------------
    int fd = -1;
    uint16_t boundPort = 0; // host byte order; 0 = ephemeral
    NetState st = NetState::Idle;
    bool hosting = false;
    // 255 until a session assigns one — never a real peer id, so replicas of
    // the host's entities are accepted even when they arrive before Welcome.
    uint8_t myPeer = 255;
    uint32_t pinValue = 0;
    std::string fail;

    std::string rendezvousSpec;
    Endpoint rendezvousEp;
    bool rendezvousTried = false; // DNS attempted for the current spec

    std::unordered_map<uint64_t, Link> links; // host: clients by endpoint key
    Link hostLink;                            // client: the host
    bool haveHost = false;
    std::vector<uint8_t> knownPeers;          // client-side peer list (incl. 0)

    // join bookkeeping
    uint32_t joinPin = 0;
    double searchStart = 0, lastDiscover = 0, lastLookup = 0, connectStart = 0,
           lastJoin = 0;
    bool lookupFailed = false;

    // host bookkeeping
    double lastRegister = 0;
    struct PunchTarget { Endpoint ep; double until; double last = 0; };
    std::vector<PunchTarget> punchTargets;

    double lastStateSend = 0;
    uint16_t stateTick = 0;
    uint32_t nextObjSerial = 1;

    std::unordered_map<uint32_t, NetObject> objects; // by netId
    std::vector<uint32_t> despawnQueue;              // entity ids, destroyed safely
    bool pendingTeardown = false;

    std::mt19937 rng{std::random_device{}()};

    // ------------------------------------------------------------------ socket

    bool openSocket(bool wantKnownPort) {
        closeSocket();
        fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) return false;

        const int on = 1;
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);

        boundPort = 0;
        if (wantKnownPort) {
            for (int i = 0; i < kGamePortCount; ++i) {
                sockaddr_in sa{};
                sa.sin_family = AF_INET;
                sa.sin_addr.s_addr = INADDR_ANY;
                sa.sin_port = htons(uint16_t(kGamePortFirst + i));
                if (::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0) {
                    boundPort = uint16_t(kGamePortFirst + i);
                    break;
                }
            }
            if (boundPort == 0)
                netLog("all discovery ports busy - hosting anyway, LAN PIN discovery "
                       "will not find this host (rendezvous/direct join still work)");
        }
        if (boundPort == 0) {
            sockaddr_in sa{};
            sa.sin_family = AF_INET;
            sa.sin_addr.s_addr = INADDR_ANY;
            sa.sin_port = 0;
            if (::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0) {
                closeSocket();
                return false;
            }
        }
        return true;
    }

    void closeSocket() {
        if (fd >= 0) ::close(fd);
        fd = -1;
        boundPort = 0;
    }

    void sendTo(const Endpoint& ep, const std::string& pkt) {
        if (fd < 0 || !ep.valid()) return;
        const sockaddr_in sa = ep.sockAddr();
        ::sendto(fd, pkt.data(), pkt.size(), 0, reinterpret_cast<const sockaddr*>(&sa),
                 sizeof(sa));
    }

    // Broadcasts to every interface's broadcast address across the whole
    // well-known host port range.
    void broadcastLan(const std::string& pkt) {
        std::vector<uint32_t> dests = {INADDR_BROADCAST};
        ifaddrs* ifs = nullptr;
        if (getifaddrs(&ifs) == 0) {
            for (ifaddrs* i = ifs; i; i = i->ifa_next) {
                if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
                if (!(i->ifa_flags & IFF_BROADCAST) || !i->ifa_broadaddr) continue;
                const uint32_t b =
                    reinterpret_cast<sockaddr_in*>(i->ifa_broadaddr)->sin_addr.s_addr;
                if (std::find(dests.begin(), dests.end(), b) == dests.end())
                    dests.push_back(b);
            }
            freeifaddrs(ifs);
        }
        for (const uint32_t ip : dests)
            for (int p = 0; p < kGamePortCount; ++p)
                sendTo({ip, htons(uint16_t(kGamePortFirst + p))}, pkt);
    }

    bool ensureRendezvous() {
        if (rendezvousSpec.empty()) return false;
        if (rendezvousEp.valid()) return true;
        if (rendezvousTried) return false;
        rendezvousTried = true;
        if (!resolve(rendezvousSpec, kRendezvousPort, rendezvousEp)) {
            netLog("cannot resolve rendezvous server \"" + rendezvousSpec + "\"");
            return false;
        }
        return true;
    }

    // --------------------------------------------------------------- reliable

    void queueReliable(Link& l, uint8_t srcPeer, const std::string& inner) {
        Writer w = packet(Reliable);
        w.u16(l.sendSeq);
        w.u8(srcPeer);
        w.raw(inner.data(), inner.size());
        l.out.push_back({l.sendSeq, std::move(w.buf), 0.0});
        l.sendSeq++;
    }

    void pumpReliable(Link& l, double now) {
        const int inFlight = std::min<int>(kWindow, int(l.out.size()));
        for (int i = 0; i < inFlight; ++i) {
            Link::Out& o = l.out[size_t(i)];
            if (now - o.lastSend >= kResendEvery) {
                sendTo(l.addr, o.pkt);
                o.lastSend = now;
            }
        }
    }

    void handleAck(Link& l, uint16_t acked) {
        while (!l.out.empty() && seqDiff(l.out.front().seq, acked) <= 0)
            l.out.pop_front();
    }

    // Delivers in-order inner payloads; replies with a cumulative ack.
    void handleReliable(Link& l, Reader& r, Scene& scene, Renderer3D& renderer) {
        const uint16_t seq = r.u16();
        const uint8_t src = r.u8();
        if (!r.ok) return;
        std::string inner(reinterpret_cast<const char*>(r.p + r.off), r.remaining());

        const int16_t d = seqDiff(seq, l.recvNext);
        if (d == 0) {
            deliverInner(l, src, inner, scene, renderer);
            l.recvNext++;
            while (true) {
                auto it = l.ahead.begin();
                if (it == l.ahead.end() || it->first != l.recvNext) break;
                // src of stashed packets was folded into the payload below
                const std::string stored = std::move(it->second);
                l.ahead.erase(it);
                deliverInner(l, uint8_t(stored[0]), stored.substr(1), scene, renderer);
                l.recvNext++;
            }
        } else if (d > 0 && d < 64) {
            std::string stored;
            stored.push_back(char(src));
            stored += inner;
            l.ahead.emplace(seq, std::move(stored));
        } // d < 0: duplicate of something already delivered

        Writer w = packet(Ack);
        w.u16(uint16_t(l.recvNext - 1));
        sendTo(l.addr, w.buf);
    }

    // ------------------------------------------------------------- inner msgs

    std::string encodeSpawn(const NetObject& o, const glm::vec3& pos,
                            const glm::vec3& rot, const glm::vec3& scale) const {
        Writer w;
        w.u8(InSpawn);
        w.u32(o.netId);
        w.u8(o.owner);
        w.str8(o.name);
        w.str8(o.meshSource);
        w.str8(o.shader);
        for (int i = 0; i < 4; ++i) w.f32(o.albedo[i]);
        w.f32(o.shininess);
        w.f32(o.specular);
        w.f32(o.uvScale);
        for (int i = 0; i < 3; ++i) w.f32(o.emissive[i]);
        w.f32(o.emissiveIntensity);
        w.f32(o.normalStrength);
        w.str8(o.albedoTex);
        w.str8(o.normalTex);
        w.str8(o.specularTex);
        w.str8(o.emissiveTex);
        for (int i = 0; i < 3; ++i) w.f32(pos[i]);
        for (int i = 0; i < 3; ++i) w.f32(rot[i]);
        for (int i = 0; i < 3; ++i) w.f32(scale[i]);
        return std::move(w.buf);
    }

    std::string encodeSpawnLive(const NetObject& o, Scene& scene) const {
        glm::vec3 pos = o.tPos, rot = o.tRot, scale = o.tScale;
        if (Entity* e = scene.find(o.entityId)) {
            pos = e->transform().position;
            rot = e->transform().rotation;
            scale = e->transform().scale;
        }
        return encodeSpawn(o, pos, rot, scale);
    }

    std::string encodeDespawn(uint32_t netId) const {
        Writer w;
        w.u8(InDespawn);
        w.u32(netId);
        return std::move(w.buf);
    }

    std::string encodePeerEvent(InnerType t, uint8_t peer) const {
        Writer w;
        w.u8(uint8_t(t));
        w.u8(peer);
        return std::move(w.buf);
    }

    std::string encodeUser(uint8_t channel, uint8_t toPeer, const std::string& data) const {
        Writer w;
        w.u8(InUser);
        w.u8(channel);
        w.u8(toPeer);
        w.u16(uint16_t(std::min<size_t>(data.size(), 65535)));
        w.raw(data.data(), std::min<size_t>(data.size(), 65535));
        return std::move(w.buf);
    }

    // Sends an inner message to every connected link (host) or the host (client).
    void broadcastReliable(const std::string& inner, uint8_t srcPeer,
                           const Link* except = nullptr) {
        if (hosting) {
            for (auto& [k, l] : links)
                if (&l != except) queueReliable(l, srcPeer, inner);
        } else if (haveHost) {
            queueReliable(hostLink, srcPeer, inner);
        }
    }

    void deliverInner(Link& from, uint8_t src, const std::string& inner, Scene& scene,
                      Renderer3D& renderer) {
        if (hosting) src = from.peer; // never trust the byte on the host
        Reader r(inner.data(), inner.size());
        const uint8_t type = r.u8();
        if (!r.ok) return;

        switch (type) {
            case InSpawn: {
                const uint32_t netId = r.u32();
                const uint8_t owner = r.u8();
                NetObject o;
                o.netId = netId;
                o.owner = owner;
                o.name = r.str8();
                o.meshSource = r.str8();
                o.shader = r.str8();
                for (int i = 0; i < 4; ++i) o.albedo[i] = r.f32();
                o.shininess = r.f32();
                o.specular = r.f32();
                o.uvScale = r.f32();
                for (int i = 0; i < 3; ++i) o.emissive[i] = r.f32();
                o.emissiveIntensity = r.f32();
                o.normalStrength = r.f32();
                o.albedoTex = r.str8();
                o.normalTex = r.str8();
                o.specularTex = r.str8();
                o.emissiveTex = r.str8();
                glm::vec3 pos, rot, scale;
                for (int i = 0; i < 3; ++i) pos[i] = r.f32();
                for (int i = 0; i < 3; ++i) rot[i] = r.f32();
                for (int i = 0; i < 3; ++i) scale[i] = r.f32();
                if (!r.ok) return;

                if (hosting) broadcastReliable(inner, src, &from);
                if (objects.count(netId) || owner == myPeer) return; // dup / echo

                spawnReplica(o, pos, rot, scale, scene, renderer);
                break;
            }
            case InDespawn: {
                const uint32_t netId = r.u32();
                if (!r.ok) return;
                if (hosting) broadcastReliable(inner, src, &from);
                auto it = objects.find(netId);
                if (it == objects.end()) return;
                despawnQueue.push_back(it->second.entityId);
                objects.erase(it);
                break;
            }
            case InUser: {
                const uint8_t channel = r.u8();
                const uint8_t toPeer = r.u8();
                const uint16_t len = r.u16();
                if (!r.need(len)) return;
                std::string data(reinterpret_cast<const char*>(r.p + r.off), len);

                if (hosting) {
                    if (toPeer == Network::kAllPeers) {
                        broadcastReliable(inner, src, &from);
                        if (net->onMessage) net->onMessage(src, channel, data);
                    } else if (toPeer == myPeer) {
                        if (net->onMessage) net->onMessage(src, channel, data);
                    } else if (Link* dst = linkByPeer(toPeer)) {
                        queueReliable(*dst, src, inner);
                    }
                } else {
                    if (net->onMessage) net->onMessage(src, channel, data);
                }
                break;
            }
            case InPeerJoined: {
                const uint8_t p = r.u8();
                if (!r.ok || hosting || p == myPeer) return;
                if (std::find(knownPeers.begin(), knownPeers.end(), p) == knownPeers.end())
                    knownPeers.push_back(p);
                if (net->onPeerJoined) net->onPeerJoined(p);
                break;
            }
            case InPeerLeft: {
                const uint8_t p = r.u8();
                if (!r.ok || hosting) return;
                std::erase(knownPeers, p);
                despawnOwnedBy(p);
                if (net->onPeerLeft) net->onPeerLeft(p);
                break;
            }
            default: break;
        }
    }

    void spawnReplica(NetObject o, const glm::vec3& pos, const glm::vec3& rot,
                      const glm::vec3& scale, Scene& scene, Renderer3D& renderer) {
        Entity& e = scene.createEntity(o.name.empty() ? "NetEntity" : o.name);
        e.transform().position = pos;
        e.transform().rotation = rot;
        e.transform().scale = scale;

        if (!o.meshSource.empty()) {
            if (o.meshSource.find("..") != std::string::npos) {
                netLog("rejecting suspicious mesh path \"" + o.meshSource + "\"");
            } else {
                auto& mr = e.add<MeshRendererComponent>();
                try {
                    if (o.meshSource == "primitive:cube")
                        mr.mesh = renderer.primitive(Primitive::Cube);
                    else if (o.meshSource == "primitive:sphere")
                        mr.mesh = renderer.primitive(Primitive::Sphere);
                    else if (o.meshSource == "primitive:plane")
                        mr.mesh = renderer.primitive(Primitive::Plane);
                    else if (o.meshSource.rfind("model:", 0) == 0)
                        mr.mesh = renderer.loadModel(o.meshSource.substr(6));
                } catch (const std::exception& ex) {
                    netLog(std::string("replica mesh load failed: ") + ex.what());
                }
                mr.material.albedo = o.albedo;
                mr.material.shininess = o.shininess;
                mr.material.specular = o.specular;
                mr.material.uvScale = o.uvScale;
                mr.material.emissive = o.emissive;
                mr.material.emissiveIntensity = o.emissiveIntensity;
                mr.material.normalStrength = o.normalStrength;
                if (!o.shader.empty()) mr.material.shader = o.shader;

                // Texture slots load by path, same trust rules as the mesh;
                // a file missing on this peer degrades the slot only.
                auto loadTex = [&](const std::string& src, const TextureSettings& s)
                    -> std::shared_ptr<Texture> {
                    if (src.empty()) return nullptr;
                    if (src.find("..") != std::string::npos) {
                        netLog("rejecting suspicious texture path \"" + src + "\"");
                        return nullptr;
                    }
                    try {
                        return renderer.loadTexture(src, s);
                    } catch (const std::exception& ex) {
                        netLog(std::string("replica texture load failed: ") + ex.what());
                        return nullptr;
                    }
                };
                mr.material.texture     = loadTex(o.albedoTex, {});
                mr.material.normalMap   = loadTex(o.normalTex, {.srgb = false});
                mr.material.specularMap = loadTex(o.specularTex, {.srgb = false});
                mr.material.emissiveMap = loadTex(o.emissiveTex, {});
            }
        }

        auto& nc = e.add<NetworkComponent>();
        nc.netId = o.netId;
        nc.owner = o.owner;
        nc.remote = true;

        o.entityId = e.id();
        o.tPos = pos;
        o.tRot = rot;
        o.tScale = scale;
        objects[o.netId] = std::move(o);
    }

    void despawnOwnedBy(uint8_t peer) {
        for (auto it = objects.begin(); it != objects.end();) {
            if (it->second.owner == peer) {
                despawnQueue.push_back(it->second.entityId);
                it = objects.erase(it);
            } else {
                ++it;
            }
        }
    }

    Link* linkByPeer(uint8_t peer) {
        for (auto& [k, l] : links)
            if (l.peer == peer) return &l;
        return nullptr;
    }

    uint8_t nextPeerId() const {
        for (uint8_t id = 1; id < kMaxPeersTotal; ++id) {
            bool used = false;
            for (const auto& [k, l] : links) used |= (l.peer == id);
            if (!used) return id;
        }
        return 0; // caller checked capacity
    }

    // ---------------------------------------------------------------- session

    bool host() {
        endSession(false); // leaving a previous session still notifies the game
        if (!openSocket(true)) {
            netLog("host(): could not bind any UDP port");
            return false;
        }
        pinValue = uint32_t(rng() % 1000000u);
        hosting = true;
        myPeer = 0;
        st = NetState::Hosting;
        lastRegister = -1e9; // register with the rendezvous server right away
        rendezvousTried = false;
        netLog("hosting on UDP port " + std::to_string(boundPort ? boundPort : 0) +
               ", PIN " + pinString());
        return true;
    }

    void join(const std::string& target) {
        endSession(false); // leaving a previous session still notifies the game
        fail.clear();

        const bool digitsOnly =
            !target.empty() && target.size() <= 9 &&
            std::all_of(target.begin(), target.end(),
                        [](unsigned char c) { return std::isdigit(c); });

        if (target.empty()) {
            setFailed("nothing to join: enter a PIN or host:port");
            return;
        }
        if (!openSocket(false)) {
            setFailed("could not open a UDP socket");
            return;
        }

        searchStart = connectStart = nowSec();
        lastDiscover = lastLookup = lastJoin = 0;
        lookupFailed = false;
        haveHost = false;

        if (digitsOnly) {
            joinPin = uint32_t(std::strtoul(target.c_str(), nullptr, 10));
            st = NetState::Searching;
        } else {
            Endpoint ep;
            if (!resolve(target, kGamePortFirst, ep)) {
                setFailed("cannot resolve \"" + target + "\"");
                return;
            }
            joinPin = 0; // direct join: the address itself is the secret
            hostFound(ep);
        }
    }

    void hostFound(const Endpoint& ep) {
        haveHost = true;
        hostLink = Link{};
        hostLink.addr = ep;
        hostLink.peer = 0;
        hostLink.lastRecv = nowSec();
        connectStart = nowSec();
        st = NetState::Connecting;
        sendJoin();
    }

    void sendJoin() {
        Writer w = packet(Join);
        w.u32(joinPin);
        w.str8("");
        sendTo(hostLink.addr, w.buf);
        lastJoin = nowSec();
    }

    void setFailed(const std::string& why) {
        closeSocket();
        haveHost = false;
        st = NetState::Failed;
        fail = why;
        netLog("join failed: " + why);
    }

    void sayBye() {
        if (fd < 0) return;
        Writer w = packet(Bye);
        if (hosting)
            for (auto& [k, l] : links) sendTo(l.addr, w.buf);
        else if (haveHost && st == NetState::Connected)
            sendTo(hostLink.addr, w.buf);
    }

    // Ends any session/attempt. Entity-side cleanup (despawning replicas,
    // resetting local netIds) needs the Scene and is deferred to update().
    void endSession(bool quiet) {
        sayBye();
        const bool wasInSession = st == NetState::Hosting || st == NetState::Connected;
        closeSocket();
        links.clear();
        punchTargets.clear();
        haveHost = false;
        hostLink = Link{};
        knownPeers.clear();
        hosting = false;
        myPeer = 255;
        pinValue = 0;
        st = NetState::Idle;
        if (!objects.empty()) pendingTeardown = true;
        if (wasInSession && !quiet && net->onDisconnected) net->onDisconnected();
    }

    void sessionLost(const std::string& why) {
        netLog("session lost: " + why);
        endSession(false);
    }

    // Runs deferred entity cleanup once update() has the scene again.
    void doTeardown(Scene& scene) {
        pendingTeardown = false;
        for (auto& [netId, o] : objects) {
            Entity* e = scene.find(o.entityId);
            NetworkComponent* nc = e ? e->get<NetworkComponent>() : nullptr;
            if (nc && !nc->remote) {
                nc->netId = 0; // re-announced by the next session
            } else if (e) {
                despawnQueue.push_back(o.entityId);
            }
        }
        objects.clear();
    }

    // ------------------------------------------------------------------ pump

    void pump(Scene& scene, Renderer3D& renderer) {
        if (fd < 0) return;
        uint8_t buf[2048];
        for (;;) {
            sockaddr_in sa{};
            socklen_t sl = sizeof(sa);
            const ssize_t k =
                recvfrom(fd, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&sa), &sl);
            if (k <= 0) break;

            Reader r(buf, size_t(k));
            const int type = parseHeader(r);
            if (type < 0) continue;
            const Endpoint from = Endpoint::of(sa);
            handlePacket(uint8_t(type), r, from, buf, size_t(k), scene, renderer);
        }
    }

    void handlePacket(uint8_t type, Reader& r, const Endpoint& from, const uint8_t* raw,
                      size_t rawLen, Scene& scene, Renderer3D& renderer) {
        const double now = nowSec();

        switch (type) {
            case Discover: {
                if (!hosting) return;
                if (r.u32() != pinValue || !r.ok) return;
                Writer w = packet(DiscoverReply);
                w.u32(pinValue);
                sendTo(from, w.buf);
                break;
            }
            case DiscoverReply: {
                if (st != NetState::Searching || r.u32() != joinPin || !r.ok) return;
                hostFound(from);
                break;
            }
            case Punch: {
                const uint32_t pin = r.u32();
                if (!r.ok) return;
                if (hosting) {
                    if (pin != pinValue) return;
                    Writer w = packet(Punch); // confirm; also keeps our NAT open
                    w.u32(pinValue);
                    sendTo(from, w.buf);
                } else if (st == NetState::Searching && pin == joinPin) {
                    hostFound(from); // the host punched through to us
                }
                break;
            }
            case Join: {
                if (!hosting) return;
                const uint32_t pin = r.u32();
                (void)r.str8(); // player name, reserved
                if (!r.ok) return;
                if (pin != 0 && pin != pinValue) {
                    Writer w = packet(Deny);
                    w.u8(DenyBadPin);
                    sendTo(from, w.buf);
                    return;
                }
                if (auto it = links.find(from.key()); it != links.end()) {
                    Writer w = packet(Welcome); // duplicate JOIN: WELCOME was lost
                    w.u8(it->second.peer);
                    sendTo(from, w.buf);
                    return;
                }
                if (int(links.size()) + 1 >= kMaxPeersTotal) {
                    Writer w = packet(Deny);
                    w.u8(DenyFull);
                    sendTo(from, w.buf);
                    return;
                }
                acceptClient(from, scene);
                break;
            }
            case Welcome: {
                if (!haveHost || from != hostLink.addr) return;
                const uint8_t id = r.u8();
                if (!r.ok) return;
                hostLink.lastRecv = now;
                if (st == NetState::Connecting) {
                    myPeer = id;
                    // reordered InPeerJoined may already have filled the list
                    if (std::find(knownPeers.begin(), knownPeers.end(), 0) == knownPeers.end())
                        knownPeers.push_back(0);
                    st = NetState::Connected;
                    netLog("connected to " + from.str() + " as peer " + std::to_string(id));
                    if (net->onConnected) net->onConnected();
                }
                break;
            }
            case Deny: {
                if (st != NetState::Connecting && st != NetState::Searching) return;
                const uint8_t reason = r.u8();
                setFailed(reason == DenyFull      ? "session is full"
                          : reason == DenyVersion ? "engine version mismatch"
                                                  : "wrong PIN");
                break;
            }
            case Reliable: {
                if (Link* l = linkFor(from)) {
                    l->lastRecv = now;
                    handleReliable(*l, r, scene, renderer);
                }
                break;
            }
            case Ack: {
                if (Link* l = linkFor(from)) {
                    l->lastRecv = now;
                    handleAck(*l, r.u16());
                }
                break;
            }
            case State: {
                Link* l = linkFor(from);
                if (!l) return;
                l->lastRecv = now;
                const uint8_t src = hosting ? l->peer : r.u8();
                if (hosting) {
                    if (r.u8() != l->peer) return; // spoofed source, drop
                    // relay the raw datagram to the other clients
                    const std::string pkt(reinterpret_cast<const char*>(raw), rawLen);
                    for (auto& [k, other] : links)
                        if (&other != l) sendTo(other.addr, pkt);
                }
                applyState(src, r, scene);
                break;
            }
            case Ping: {
                if (Link* l = linkFor(from)) l->lastRecv = now;
                Writer w = packet(Pong);
                w.u32(r.u32());
                if (r.ok) sendTo(from, w.buf);
                break;
            }
            case Pong: {
                if (Link* l = linkFor(from)) {
                    l->lastRecv = now;
                    const uint32_t echoed = r.u32();
                    if (r.ok) l->rttMs = float(uint32_t(nowMs32() - echoed));
                }
                break;
            }
            case UserUnreliable: {
                Link* l = linkFor(from);
                if (!l) return;
                l->lastRecv = now;
                uint8_t src = r.u8();
                const uint8_t channel = r.u8();
                const uint8_t toPeer = r.u8();
                const uint16_t len = r.u16();
                if (!r.need(len)) return;
                std::string data(reinterpret_cast<const char*>(r.p + r.off), len);
                if (hosting) {
                    src = l->peer;
                    if (toPeer == Network::kAllPeers || toPeer == myPeer)
                        if (net->onMessage) net->onMessage(src, channel, data);
                    if (toPeer != myPeer) {
                        Writer w = packet(UserUnreliable);
                        w.u8(src);
                        w.u8(channel);
                        w.u8(toPeer);
                        w.u16(len);
                        w.raw(data.data(), data.size());
                        for (auto& [k, other] : links) {
                            if (&other == l) continue;
                            if (toPeer == Network::kAllPeers || toPeer == other.peer)
                                sendTo(other.addr, w.buf);
                        }
                    }
                } else {
                    if (net->onMessage) net->onMessage(src, channel, data);
                }
                break;
            }
            case Bye: {
                if (hosting) {
                    if (auto it = links.find(from.key()); it != links.end())
                        clientLeft(it->second, "left");
                } else if (haveHost && from == hostLink.addr) {
                    sessionLost("the host closed the session");
                }
                break;
            }
            // ---- rendezvous server replies ---------------------------------
            case RegisterOk: {
                if (!hosting) return;
                if (r.u8() == 1 && r.ok) { // PIN owned by someone else: pick another
                    pinValue = uint32_t(rng() % 1000000u);
                    lastRegister = -1e9;
                    netLog("rendezvous PIN collision, new PIN " + pinString());
                }
                break;
            }
            case PeerInfo: {
                // ip/port arrive as the raw network-order values the server saw
                const uint32_t ip = r.u32();
                const uint16_t port = r.u16();
                const Endpoint ep{ip, port};
                if (!r.ok || !ep.valid()) return;
                if (hosting) {
                    punchTargets.push_back({ep, now + kPunchFor, 0.0});
                } else if (st == NetState::Searching) {
                    hostFound(ep); // JOIN retries double as hole punches
                }
                break;
            }
            case LookupFail: {
                if (st == NetState::Searching) lookupFailed = true;
                break;
            }
            default: break;
        }
    }

    Link* linkFor(const Endpoint& from) {
        if (hosting) {
            auto it = links.find(from.key());
            return it == links.end() ? nullptr : &it->second;
        }
        return (haveHost && from == hostLink.addr) ? &hostLink : nullptr;
    }

    void acceptClient(const Endpoint& from, Scene& scene) {
        Link l;
        l.addr = from;
        l.peer = nextPeerId();
        l.lastRecv = nowSec();
        Link& stored = links.emplace(from.key(), std::move(l)).first->second;

        Writer w = packet(Welcome);
        w.u8(stored.peer);
        sendTo(from, w.buf);
        netLog("peer " + std::to_string(stored.peer) + " joined from " + from.str());

        // Bring the newcomer up to date: who is here, what exists.
        for (auto& [k, other] : links) {
            if (&other == &stored) continue;
            queueReliable(stored, myPeer, encodePeerEvent(InPeerJoined, other.peer));
            queueReliable(other, myPeer, encodePeerEvent(InPeerJoined, stored.peer));
        }
        for (auto& [netId, o] : objects)
            queueReliable(stored, o.owner, encodeSpawnLive(o, scene));

        if (net->onPeerJoined) net->onPeerJoined(stored.peer);
    }

    void clientLeft(Link& l, const std::string& why) {
        const uint8_t gone = l.peer;
        netLog("peer " + std::to_string(gone) + " " + why);
        links.erase(l.addr.key()); // l is dangling from here on
        for (auto& [k, other] : links)
            queueReliable(other, myPeer, encodePeerEvent(InPeerLeft, gone));
        despawnOwnedBy(gone);
        if (net->onPeerLeft) net->onPeerLeft(gone);
    }

    // ---------------------------------------------------------------- ticking

    void tick(Scene& scene, Renderer3D& renderer) {
        const double now = nowSec();

        if (st == NetState::Searching) {
            if (now - searchStart > kSearchTimeout) {
                setFailed(rendezvousSpec.empty()
                              ? "host not found on the LAN (for internet play set "
                                "$VKE_RENDEZVOUS or join by host:port)"
                          : lookupFailed ? "PIN not registered at the rendezvous server"
                                         : "host not found (LAN + rendezvous)");
                return;
            }
            if (now - lastDiscover > kDiscoverEvery) {
                Writer w = packet(Discover);
                w.u32(joinPin);
                broadcastLan(w.buf);
                lastDiscover = now;
            }
            if (now - searchStart > kLookupAfter && ensureRendezvous() &&
                now - lastLookup > kLookupEvery) {
                Writer w = packet(Lookup);
                w.u32(joinPin);
                sendTo(rendezvousEp, w.buf);
                lastLookup = now;
            }
            return;
        }

        if (st == NetState::Connecting) {
            if (now - connectStart > kJoinTimeout) {
                setFailed("found the host but it did not answer");
                return;
            }
            if (now - lastJoin > kJoinEvery) sendJoin();
            return;
        }

        if (st == NetState::Hosting) {
            if (ensureRendezvous() && now - lastRegister > kRegisterEvery) {
                Writer w = packet(Register);
                w.u32(pinValue);
                sendTo(rendezvousEp, w.buf);
                lastRegister = now;
            }
            for (auto& t : punchTargets) {
                if (now - t.last > kPunchEvery) {
                    Writer w = packet(Punch);
                    w.u32(pinValue);
                    sendTo(t.ep, w.buf);
                    t.last = now;
                }
            }
            std::erase_if(punchTargets, [&](const PunchTarget& t) { return now > t.until; });

            std::vector<uint64_t> dead;
            for (auto& [k, l] : links) {
                pumpReliable(l, now);
                if (now - l.lastPing > kPingEvery) {
                    Writer w = packet(Ping);
                    w.u32(nowMs32());
                    sendTo(l.addr, w.buf);
                    l.lastPing = now;
                }
                if (now - l.lastRecv > kPeerTimeout) dead.push_back(k);
            }
            for (const uint64_t k : dead)
                if (auto it = links.find(k); it != links.end())
                    clientLeft(it->second, "timed out");
        }

        if (st == NetState::Connected) {
            pumpReliable(hostLink, now);
            if (now - hostLink.lastPing > kPingEvery) {
                Writer w = packet(Ping);
                w.u32(nowMs32());
                sendTo(hostLink.addr, w.buf);
                hostLink.lastPing = now;
            }
            if (now - hostLink.lastRecv > kPeerTimeout) {
                sessionLost("lost the connection to the host");
                return;
            }
        }

        if (st == NetState::Hosting || st == NetState::Connected) {
            replicate(scene);
            if (now - lastStateSend > kStateEvery) {
                sendStates(scene);
                lastStateSend = now;
            }
        }
        (void)renderer;
    }

    // Announces new local networked entities, despawns removed ones.
    void replicate(Scene& scene) {
        std::unordered_set<uint32_t> seen;
        scene.forEach<NetworkComponent>([&](Entity& e, NetworkComponent& nc) {
            if (nc.remote) {
                seen.insert(nc.netId);
                return;
            }
            if (nc.netId == 0) {
                nc.netId = (uint32_t(myPeer) << 24) | (nextObjSerial++ & 0xFFFFFFu);
                nc.owner = myPeer;

                NetObject o;
                o.netId = nc.netId;
                o.owner = myPeer;
                o.name = e.name;
                o.entityId = e.id();
                if (auto* mr = e.get<MeshRendererComponent>()) {
                    o.meshSource = mr->mesh ? mr->mesh->source : "";
                    o.shader = mr->material.shader;
                    o.albedo = mr->material.albedo;
                    o.shininess = mr->material.shininess;
                    o.specular = mr->material.specular;
                    o.uvScale = mr->material.uvScale;
                    o.emissive = mr->material.emissive;
                    o.emissiveIntensity = mr->material.emissiveIntensity;
                    o.normalStrength = mr->material.normalStrength;
                    o.albedoTex = Texture::pathOf(mr->material.texture);
                    o.normalTex = Texture::pathOf(mr->material.normalMap);
                    o.specularTex = Texture::pathOf(mr->material.specularMap);
                    o.emissiveTex = Texture::pathOf(mr->material.emissiveMap);
                }
                broadcastReliable(encodeSpawn(o, e.transform().position,
                                              e.transform().rotation, e.transform().scale),
                                  myPeer);
                objects[nc.netId] = std::move(o);
            }
            if (auto it = objects.find(nc.netId); it != objects.end())
                it->second.entityId = e.id();
            seen.insert(nc.netId);
        });

        for (auto it = objects.begin(); it != objects.end();) {
            if (seen.count(it->first)) {
                ++it;
                continue;
            }
            if (it->second.owner == myPeer)
                broadcastReliable(encodeDespawn(it->first), myPeer);
            // (remote replicas destroyed by the game just stop being tracked)
            it = objects.erase(it);
        }
    }

    void sendStates(Scene& scene) {
        if (hosting && links.empty()) return;
        if (!hosting && !haveHost) return;

        struct Entry {
            uint32_t netId;
            glm::vec3 pos, rot, scale;
        };
        std::vector<Entry> mine;
        for (auto& [netId, o] : objects) {
            if (o.owner != myPeer) continue;
            Entity* e = scene.find(o.entityId);
            if (!e) continue;
            mine.push_back({netId, e->transform().position, e->transform().rotation,
                            e->transform().scale});
        }
        if (mine.empty()) return;

        stateTick++;
        for (size_t i = 0; i < mine.size(); i += kStatePerPkt) {
            const size_t count = std::min<size_t>(kStatePerPkt, mine.size() - i);
            Writer w = packet(State);
            w.u8(myPeer);
            w.u16(stateTick);
            w.u8(uint8_t(count));
            for (size_t j = i; j < i + count; ++j) {
                const Entry& en = mine[j];
                w.u32(en.netId);
                for (int a = 0; a < 3; ++a) w.f32(en.pos[a]);
                for (int a = 0; a < 3; ++a) w.f32(en.rot[a]);
                for (int a = 0; a < 3; ++a) w.f32(en.scale[a]);
            }
            if (hosting)
                for (auto& [k, l] : links) sendTo(l.addr, w.buf);
            else
                sendTo(hostLink.addr, w.buf);
        }
    }

    void applyState(uint8_t src, Reader& r, Scene& scene) {
        const uint16_t tick = r.u16();
        const uint8_t count = r.u8();
        for (int i = 0; i < count && r.ok; ++i) {
            const uint32_t netId = r.u32();
            glm::vec3 pos, rot, scale;
            for (int a = 0; a < 3; ++a) pos[a] = r.f32();
            for (int a = 0; a < 3; ++a) rot[a] = r.f32();
            for (int a = 0; a < 3; ++a) scale[a] = r.f32();
            if (!r.ok) return;

            auto it = objects.find(netId);
            if (it == objects.end()) continue; // spawn hasn't arrived yet
            NetObject& o = it->second;
            if (o.owner == myPeer || o.owner != src) continue;
            if (o.anyState && seqDiff(tick, o.lastTick) <= 0) continue; // stale
            o.lastTick = tick;

            if (!o.anyState) { // first update: snap into place
                o.anyState = true;
                if (Entity* e = scene.find(o.entityId)) {
                    e->transform().position = pos;
                    e->transform().rotation = rot;
                    e->transform().scale = scale;
                }
            }
            o.tPos = pos;
            o.tRot = rot;
            o.tScale = scale;
            o.hasTarget = true;
        }
    }

    // Eases remote replicas toward their latest received transform.
    void smooth(Scene& scene, float dt) {
        for (auto& [netId, o] : objects) {
            if (o.owner == myPeer || !o.hasTarget) continue;
            Entity* e = scene.find(o.entityId);
            if (!e) continue;
            auto& t = e->transform();

            float rate = 12.0f;
            if (auto* nc = e->get<NetworkComponent>()) rate = nc->lerpRate;

            if (rate <= 0.0f || glm::distance(t.position, o.tPos) > kSnapDistance) {
                t.position = o.tPos;
                t.rotation = o.tRot;
                t.scale = o.tScale;
                continue;
            }
            const float a = 1.0f - std::exp(-rate * dt);
            t.position = glm::mix(t.position, o.tPos, a);
            t.scale = glm::mix(t.scale, o.tScale, a);
            for (int i = 0; i < 3; ++i) t.rotation[i] = angleLerp(t.rotation[i], o.tRot[i], a);
        }
    }

    void flushDespawns(Scene& scene, Renderer3D& renderer) {
        if (despawnQueue.empty()) return;
        renderer.waitIdle(); // replica meshes may be referenced by in-flight frames
        for (const uint32_t id : despawnQueue) scene.destroyEntity(id);
        despawnQueue.clear();
    }

    // ------------------------------------------------------------- public api

    void update(Scene& scene, Renderer3D& renderer, float dt) {
        if (pendingTeardown) doTeardown(scene);
        if (fd >= 0) {
            pump(scene, renderer);
            tick(scene, renderer);
        }
        smooth(scene, dt);
        flushDespawns(scene, renderer);
    }

    void sendUser(uint8_t channel, const std::string& data, bool reliable, uint8_t toPeer) {
        if (st != NetState::Hosting && st != NetState::Connected) return;
        if (toPeer == myPeer) return;

        if (reliable) {
            const std::string inner = encodeUser(channel, toPeer, data);
            if (hosting) {
                if (toPeer == Network::kAllPeers) {
                    broadcastReliable(inner, myPeer);
                } else if (Link* l = linkByPeer(toPeer)) {
                    queueReliable(*l, myPeer, inner);
                }
            } else {
                queueReliable(hostLink, myPeer, inner);
            }
            return;
        }

        Writer w = packet(UserUnreliable);
        w.u8(myPeer);
        w.u8(channel);
        w.u8(toPeer);
        const size_t len = std::min<size_t>(data.size(), 1100);
        w.u16(uint16_t(len));
        w.raw(data.data(), len);
        if (hosting) {
            for (auto& [k, l] : links)
                if (toPeer == Network::kAllPeers || toPeer == l.peer) sendTo(l.addr, w.buf);
        } else {
            sendTo(hostLink.addr, w.buf);
        }
    }

    std::string pinString() const {
        char b[8];
        std::snprintf(b, sizeof(b), "%06u", pinValue);
        return b;
    }
};

// ==================================================================== Network

Network::Network() : impl_(std::make_unique<Impl>(this)) {}
Network::~Network() = default;

bool Network::host() { return impl_->host(); }
void Network::join(const std::string& pinOrAddress) { impl_->join(pinOrAddress); }
void Network::disconnect() { impl_->endSession(false); }

void Network::setRendezvous(const std::string& address) {
    impl_->rendezvousSpec = address;
    impl_->rendezvousEp = Endpoint{};
    impl_->rendezvousTried = false;
}
std::string Network::rendezvous() const { return impl_->rendezvousSpec; }

NetState Network::state() const { return impl_->st; }
bool Network::inSession() const {
    return impl_->st == NetState::Hosting || impl_->st == NetState::Connected;
}
bool Network::isHost() const { return impl_->st == NetState::Hosting; }
uint8_t Network::peerId() const { return inSession() ? impl_->myPeer : 0; }
std::string Network::pin() const {
    return impl_->st == NetState::Hosting ? impl_->pinString() : "";
}
std::string Network::failReason() const { return impl_->fail; }

std::vector<uint8_t> Network::peers() const {
    std::vector<uint8_t> out;
    if (impl_->st == NetState::Hosting) {
        for (const auto& [k, l] : impl_->links) out.push_back(l.peer);
        std::sort(out.begin(), out.end());
    } else if (impl_->st == NetState::Connected) {
        out = impl_->knownPeers;
        std::sort(out.begin(), out.end());
    }
    return out;
}

float Network::rttMs(uint8_t peer) const {
    if (impl_->st == NetState::Connected) return impl_->hostLink.rttMs;
    if (impl_->st == NetState::Hosting)
        if (const Impl::Link* l = impl_->linkByPeer(peer)) return l->rttMs;
    return 0.0f;
}

void Network::send(uint8_t channel, const std::string& data, bool reliable, uint8_t toPeer) {
    impl_->sendUser(channel, data, reliable, toPeer);
}

void Network::update(Scene& scene, Renderer3D& renderer, float dt) {
    impl_->update(scene, renderer, dt);
}

} // namespace vke
