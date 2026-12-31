#include "vke/Network.hpp"

#include "../serial/SceneJson.hpp"
#include "Protocol.hpp"
#include "vke/Renderer3D.hpp"
#include "vke/Scene.hpp"
#include "vke/SceneSerializer.hpp"
#include "vke/ScriptHost.hpp"
#include "vke/Trace.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vke {

using namespace net;
using nlohmann::json;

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
constexpr size_t kChunk         = kMaxPacket - 8; // longer reliable messages are split
constexpr int    kStatePerPkt   = 26;   // 26 * 40 B + header < kMaxPacket
constexpr float  kSnapDistance  = 8.0f; // remote moved this far -> teleport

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

void writeVec(Writer& w, const glm::vec3& v) {
    for (int i = 0; i < 3; ++i) w.f32(v[i]);
}

glm::vec3 readVec(Reader& r) {
    glm::vec3 v;
    for (int i = 0; i < 3; ++i) v[i] = r.f32();
    return v;
}

// A script value: its type, then its bytes.
std::string encodeValue(const PropValue& value) {
    Writer w;
    w.u8(uint8_t(value.index()));
    std::visit([&](const auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, float>) w.f32(v);
        else if constexpr (std::is_same_v<T, int>) w.u32(uint32_t(v));
        else if constexpr (std::is_same_v<T, bool>) w.u8(v);
        else if constexpr (std::is_same_v<T, glm::vec3>) writeVec(w, v);
        else if constexpr (std::is_same_v<T, EntityRef>) w.u64(v.uuid);
        else {
            w.u32(uint32_t(v.size()));
            w.raw(v.data(), v.size());
        }
    }, value);
    return std::move(w.buf);
}

PropValue readValue(Reader& r) {
    switch (r.u8()) {
        case 0: return r.f32();
        case 1: return int(r.u32());
        case 2: return r.u8() != 0;
        case 3: return readVec(r);
        case 4: {
            const uint32_t size = r.u32();
            if (!r.need(size)) return std::string();
            r.off += size;
            return std::string(reinterpret_cast<const char*>(r.p + r.off - size), size);
        }
        case 5: return EntityRef(r.u64());
        default: r.ok = false; return 0;
    }
}

// An entity and what is below it, without entities that are networked
// themselves.
template <class F>
void forWhole(Entity& root, F&& visit) {
    visit(root);
    for (Entity* child : root.children())
        if (!child->has<NetworkComponent>()) forWhole(*child, visit);
}

// Every VKE_SYNC value of an entity, with a name that is the same everywhere:
// the uuid of the entity, the script slot and the member. Slot 255 is the
// entity's own switch, see Entity::setActive.
constexpr uint8_t kSwitch = 255;
template <class F>
void forEachSynced(Entity& root, F&& visit) {
    forWhole(root, [&](Entity& e) {
        Writer own;
        own.u64(e.uuid());
        own.u8(kSwitch);
        visit(own.buf, encodeValue(e.activeSelf()));
        auto* scripts = e.get<ScriptComponent>();
        for (size_t i = 0; scripts && i < scripts->slots.size(); ++i) {
            const ScriptSlot& slot = scripts->slots[i];
            for (size_t k = 0; slot.instance && k < slot.desc->propCount; ++k) {
                const PropDesc& prop = slot.desc->props[k];
                if (!prop.sync) continue;
                Writer key;
                key.u64(e.uuid());
                key.u8(uint8_t(i));
                key.raw(prop.name, std::strlen(prop.name));
                visit(key.buf, encodeValue(ScriptHost::read(*slot.instance, prop)));
            }
        }
    });
}

void applySynced(Scene& scene, const std::string& key, const std::string& value) {
    Reader k(key.data(), key.size()), v(value.data(), value.size());
    Entity* e = scene.findByUuid(k.u64());
    const size_t index = k.u8();
    const std::string name = k.rest();
    if (e && index == kSwitch) {
        const PropValue on = readValue(v);
        if (const bool* value = std::get_if<bool>(&on)) e->setActive(*value);
        return;
    }
    auto* scripts = e ? e->get<ScriptComponent>() : nullptr;
    if (!scripts || index >= scripts->slots.size()) return;
    ScriptSlot& slot = scripts->slots[index];
    PropValue incoming = readValue(v);
    if (slot.instance) {
        for (size_t i = 0; i < slot.desc->propCount; ++i)
            if (slot.desc->props[i].sync && name == slot.desc->props[i].name)
                ScriptHost::write(*slot.instance, slot.desc->props[i], incoming);
        return;
    }
    // Not created yet: it starts with this value.
    std::erase_if(slot.props, [&](const auto& prop) { return prop.first == name; });
    slot.props.emplace_back(name, std::move(incoming));
}

// Copies have no parent on the other computers, so those get the final pose.
// Entities of the scene file are in the same place everywhere.
Transform poseOf(const Entity& e, bool placed) {
    return e.parent() && !placed ? Transform::fromMatrix(e.worldMatrix(), e.transform()) : e.transform();
}

// Everything needed to build the entity on another computer.
std::string describe(Entity& e, bool placed, Scene& scene, Renderer3D& renderer) {
    forWhole(e, [](Entity& part) {
        if (auto* scripts = part.get<ScriptComponent>())
            for (auto& slot : scripts->slots) ScriptHost::captureProps(slot);
    });
    json root = json::parse(SceneSerializer(scene, renderer).copy({e.id()}));
    if (placed) return root.dump();
    json entity;
    for (const json& candidate : root["entities"])
        if (scenejson::idFrom(candidate["id"]) == e.uuid()) entity = candidate;
    entity.erase("parent");
    if (!entity.contains("prefab")) // made in code, where scripts and bodies stay with the owner
        for (auto it = entity.begin(); it != entity.end();) {
            const bool kept = it.key() == "id" || it.key() == "name" || it.key() == "transform" ||
                              it.key() == "meshRenderer" || it.key() == "sprite";
            it = kept ? std::next(it) : entity.erase(it);
        }
    root["entities"] = json::array({std::move(entity)});
    return root.dump();
}

// Another computer must not make this one read files outside the project.
bool safePaths(const std::string& text) {
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded()) return false;
    bool safe = true;
    scenejson::forEachAssetPath(root, [&](const std::string& path) {
        const std::filesystem::path file(path);
        safe &= !file.is_absolute() && std::find(file.begin(), file.end(), "..") == file.end();
        return path;
    });
    return safe;
}

} // namespace

// =============================================================== Network::Impl

struct Network::Impl {
    explicit Impl(Network* api) : net(api) {
        if (const char* env = std::getenv("VKE_RENDEZVOUS")) rendezvousSpec = env;
    }

    ~Impl() {
        sayBye();
        transport->close();
    }

    Network* net; // for the public callback std::functions

    // ---- link: one reliable connection (host keeps one per client) ---------
    struct Link {
        NetAddress addr;
        uint8_t peer = 0;

        struct Out {
            uint16_t seq;
            std::string pkt;   // full datagram, ready to resend
            double lastSend = 0.0;
        };
        uint16_t sendSeq = 0;                          // next outgoing seq
        std::deque<Out> out;                           // front kWindow are in flight
        uint16_t recvNext = 0;                         // next expected incoming seq
        std::map<uint16_t, std::string, SeqLess> ahead; // out-of-order packets, from srcPeer on
        std::string partial;                           // start of a split message

        double lastRecv = 0.0, lastPing = 0.0;
        float rttMs = 0.0f;
    };

    // ---- one replicated object ----------------------------------------------
    struct NetObject {
        uint8_t owner = 0;
        bool placed = false;
        uint64_t uuid = 0;
        uint32_t entityId = 0; // 0 = waits for the scene to load
        // Script values as they were last sent or received.
        std::map<std::string, std::string> synced;
        // Only for copies: how to build one, where it is going, and the bodies
        // that were made kinematic.
        std::string scene;
        std::vector<uint64_t> frozen;
        bool hasTarget = false, anyState = false;
        glm::vec3 tPos{0.0f}, tRot{0.0f}, tScale{1.0f};
        uint16_t lastTick = 0;
    };

    // ---- state ---------------------------------------------------------------
    std::unique_ptr<NetTransport> transport = udpTransport();
    NetState st = NetState::Idle;
    bool hosting = false;
    uint8_t myPeer = 255; // until a session assigns one
    uint32_t pinValue = 0;
    std::string fail;

    std::string rendezvousSpec;
    NetAddress rendezvousEp;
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
    struct PunchTarget { NetAddress ep; double until; double last = 0; };
    std::vector<PunchTarget> punchTargets;

    double lastStateSend = 0;
    uint16_t stateTick = 0;
    uint32_t nextObjSerial = 1;

    std::map<uint32_t, NetObject> objects; // by netId
    std::vector<NetRequest> requests;      // for scripts on this computer
    bool pendingTeardown = false;
    int sessions = 0; // counts the ones that ended
    bool idle = false; // the GPU is done with everything drawn so far

    // Scenes: the host decides, the others follow.
    std::string scenePath;          // the scene this computer plays
    std::string following;          // the one it should load next
    bool switching = false;         // until that is loaded, new copies wait
    bool sceneMoved = false;        // host: tell the others
    bool sceneKnown = false;        // client: the host has said where it is
    bool sceneComplete = false;     // client: the host has announced everything in it

    void sendTo(const NetAddress& to, const std::string& pkt) { transport->send(to, pkt); }

    bool ensureRendezvous() {
        if (rendezvousSpec.empty()) return false;
        if (rendezvousEp.valid()) return true;
        if (rendezvousTried) return false;
        rendezvousTried = true;
        if (!transport->resolve(rendezvousSpec, kRendezvousPort, rendezvousEp)) {
            netLog("cannot resolve rendezvous server \"" + rendezvousSpec + "\"");
            return false;
        }
        return true;
    }

    // --------------------------------------------------------------- reliable

    void queueReliable(Link& l, uint8_t srcPeer, const std::string& inner) {
        for (size_t at = 0; at == 0 || at < inner.size(); at += kChunk) {
            Writer w = packet(Reliable);
            w.u16(l.sendSeq);
            w.u8(srcPeer);
            w.u8(at + kChunk < inner.size());
            w.raw(inner.data() + at, std::min(kChunk, inner.size() - at));
            l.out.push_back({l.sendSeq, std::move(w.buf), 0.0});
            l.sendSeq++;
        }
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

    // Delivers in-order messages; replies with a cumulative ack.
    void handleReliable(Link& l, Reader& r, Scene& scene, Renderer3D& renderer) {
        const uint16_t seq = r.u16();
        const std::string body = r.rest();
        if (!r.ok || body.size() < 2) return;
        // Up to 64 early ones wait. An older one was delivered already.
        if (const int16_t d = seqDiff(seq, l.recvNext); d >= 0 && d < 64) l.ahead.emplace(seq, body);

        std::vector<std::pair<uint8_t, std::string>> ready;
        for (auto it = l.ahead.begin(); it != l.ahead.end() && it->first == l.recvNext; it = l.ahead.erase(it)) {
            l.partial.append(it->second, 2);
            if (!it->second[1]) ready.emplace_back(uint8_t(it->second[0]), std::exchange(l.partial, {}));
            l.recvNext++;
        }
        Writer w = packet(Ack);
        w.u16(uint16_t(l.recvNext - 1));
        sendTo(l.addr, w.buf);

        // Any message may end the session, and the link with it.
        const uint8_t peer = l.peer;
        const int session = sessions;
        for (const auto& [src, inner] : ready)
            if (session == sessions) deliver(peer, hosting ? peer : src, inner, scene, renderer);
    }

    // ------------------------------------------------------------- inner msgs

    std::string encodeSpawn(uint32_t netId, const NetObject& o, Scene& scene, Renderer3D& renderer) const {
        Entity& e = *scene.find(o.entityId);
        Writer w;
        w.u8(InSpawn);
        w.u32(netId);
        w.u8(o.owner);
        w.u8(o.placed);
        w.u64(o.uuid);
        const Transform t = poseOf(e, o.placed);
        for (const glm::vec3& v : {t.position, t.rotation, t.scale}) writeVec(w, v);
        const std::string text = describe(e, o.placed, scene, renderer);
        w.raw(text.data(), text.size());
        return std::move(w.buf);
    }

    // All script values, for a scene entity that the others have already. Or
    // only what differs from `last`, which is updated: "" if nothing does.
    static std::string encodeSynced(uint32_t netId, Entity& e, std::map<std::string, std::string>* last = nullptr) {
        Writer w;
        w.u8(InSync);
        w.u32(netId);
        const size_t empty = w.buf.size();
        forEachSynced(e, [&](const std::string& key, const std::string& value) {
            if (last && std::exchange((*last)[key], value) == value) return;
            w.str8(key);
            w.raw(value.data(), value.size());
        });
        return last && w.buf.size() == empty ? "" : std::move(w.buf);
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
        w.raw(data.data(), data.size());
        return std::move(w.buf);
    }

    std::string encodeScene() const {
        Writer w;
        w.u8(InScene);
        w.raw(scenePath.data(), scenePath.size());
        return std::move(w.buf);
    }

    // Sends an inner message to every connected link (host) or the host (client).
    void broadcastReliable(const std::string& inner, uint8_t srcPeer, int exceptPeer = -1) {
        if (hosting) {
            for (auto& [k, l] : links)
                if (l.peer != exceptPeer) queueReliable(l, srcPeer, inner);
        } else if (haveHost) {
            queueReliable(hostLink, srcPeer, inner);
        }
    }

    // Callbacks are game code. Whatever they throw must not end the program.
    template <class... Args>
    static void notify(const char* name, const std::function<void(Args...)>& callback, std::type_identity_t<Args>... args) {
        if (!callback) return;
        try {
            const auto run = callback; // it may replace itself
            run(args...);
        } catch (const std::exception& e) {
            detail::reportError(std::string("network().") + name + " failed: " + e.what());
        }
    }

    // `from` is the peer at the other end of the link, `src` the one who wrote
    // the message. They differ for what the host passes on.
    void deliver(uint8_t from, uint8_t src, const std::string& inner, Scene& scene, Renderer3D& renderer) {
        Reader r(inner.data(), inner.size());
        const uint8_t type = r.u8();
        switch (type) {
            case InSpawn: {
                const uint32_t netId = r.u32();
                NetObject o;
                o.owner = r.u8();
                o.placed = r.u8();
                o.uuid = r.u64();
                o.tPos = readVec(r);
                o.tRot = readVec(r);
                o.tScale = readVec(r);
                o.scene = r.rest();
                if (!r.ok || (hosting && (o.owner != src || netId >> 24 != src || o.placed))) return;
                if (hosting) broadcastReliable(inner, src, from);
                if (o.owner == myPeer) return;
                const auto [it, fresh] = objects.try_emplace(netId, std::move(o));
                if (fresh && !switching) build(it, scene, renderer);
                break;
            }
            case InDespawn: {
                const uint32_t netId = r.u32();
                if (!r.ok || (hosting && netId >> 24 != src)) return;
                if (hosting) broadcastReliable(inner, src, from);
                const auto it = objects.find(netId);
                if (it == objects.end()) return;
                const uint32_t entity = it->second.entityId;
                objects.erase(it);
                destroy(entity, scene, renderer);
                break;
            }
            case InSync: {
                const uint32_t netId = r.u32();
                if (!r.ok || (hosting && netId >> 24 != src)) return;
                if (hosting) broadcastReliable(inner, src, from);
                const auto it = objects.find(netId);
                if (it == objects.end()) return;
                while (r.remaining()) {
                    const std::string key = r.str8();
                    const size_t begin = r.off;
                    readValue(r);
                    if (!r.ok) return;
                    std::string value(reinterpret_cast<const char*>(r.p + begin), r.off - begin);
                    if (it->second.entityId) applySynced(scene, key, value);
                    it->second.synced[key] = std::move(value);
                }
                break;
            }
            case InUser: {
                const uint8_t channel = r.u8();
                const uint8_t toPeer = r.u8();
                if (!r.ok) return;
                if (hosting && toPeer == Network::kAllPeers) broadcastReliable(inner, src, from);
                if (hosting && toPeer != myPeer && toPeer != Network::kAllPeers) {
                    if (Link* dst = linkByPeer(toPeer)) queueReliable(*dst, src, inner);
                    return;
                }
                notify("onMessage", net->onMessage, src, channel, r.rest());
                break;
            }
            case InRequest: {
                const uint8_t toPeer = r.u8();
                NetRequest request{src, r.u64(), r.rest()};
                if (!r.ok) return;
                if (toPeer == myPeer) requests.push_back(std::move(request));
                else if (Link* dst = hosting ? linkByPeer(toPeer) : nullptr) queueReliable(*dst, src, inner);
                break;
            }
            case InPeerJoined: {
                const uint8_t p = r.u8();
                if (!r.ok || hosting || p == myPeer) return;
                if (std::find(knownPeers.begin(), knownPeers.end(), p) == knownPeers.end())
                    knownPeers.push_back(p);
                notify("onPeerJoined", net->onPeerJoined, p);
                break;
            }
            case InPeerLeft: {
                const uint8_t p = r.u8();
                if (!r.ok || hosting) return;
                std::erase(knownPeers, p);
                despawnOwnedBy(p, scene, renderer);
                notify("onPeerLeft", net->onPeerLeft, p);
                break;
            }
            case InScene: {
                if (hosting) return;
                const std::string path = r.rest();
                // Someone who has just joined may be there already.
                const bool there = !std::exchange(sceneKnown, true) && path == scenePath;
                sceneComplete = false;
                if (there) return;
                following = path;
                switching = true;
                std::erase_if(objects, [&](const auto& o) { return o.second.owner != myPeer; });
                break;
            }
            case InReady: {
                if (!hosting) sceneComplete = true;
                break;
            }
            default: break;
        }
    }

    void destroy(uint32_t entity, Scene& scene, Renderer3D& renderer) {
        if (!idle) renderer.waitIdle(); // meshes may be referenced by in-flight frames
        idle = true;
        scene.destroyEntity(entity);
    }

    // The parts of a networked prefab follow its root, they are not networked
    // themselves.
    static void detachParts(Entity& root, uint64_t instance) {
        for (Entity* child : root.children()) {
            if (const auto* link = child->get<PrefabLink>(); link && link->instance == instance) child->remove<NetworkComponent>();
            detachParts(*child, instance);
        }
    }

    // Puts a copy of someone else's entity into the scene.
    void build(std::map<uint32_t, NetObject>::iterator at, Scene& scene, Renderer3D& renderer) {
        NetObject& o = at->second;
        Entity* e = o.placed ? scene.findByUuid(o.uuid) : nullptr;
        if (!e) {
            SceneSerializer io(scene, renderer);
            std::string error = "it refers to a file outside the project";
            if (safePaths(o.scene)) io.paste(o.scene, error, true);
            for (const auto& text : io.warnings()) warn(text);
            e = scene.findByUuid(o.uuid);
            if (!e) {
                warn("Cannot show an entity of player " + std::to_string(o.owner) + ": " + error);
                objects.erase(at);
                return;
            }
            // The copy follows as a whole, and must not take over the view.
            detachParts(*e, o.uuid);
            e->remove<NetworkComponent>();
            forWhole(*e, [&](Entity& part) {
                if (auto* camera = part.get<CameraComponent>()) camera->primary = false;
            });
        }
        auto& nc = e->has<NetworkComponent>() ? *e->get<NetworkComponent>() : e->add<NetworkComponent>();
        nc.netId = at->first;
        nc.owner = o.owner;
        nc.remote = true;
        nc.placed = o.placed;
        o.entityId = e->id();
        e->transform().position = o.tPos;
        e->transform().rotation = o.tRot;
        e->transform().scale = o.tScale;
        forWhole(*e, [&](Entity& part) {
            auto* body = part.get<RigidBodyComponent>();
            if (!body || body->kinematic) return;
            body->kinematic = true;
            body->velocity = glm::vec3(0);
            o.frozen.push_back(part.uuid());
        });
        for (const auto& [key, value] : o.synced) applySynced(scene, key, value);
    }

    void despawnOwnedBy(uint8_t peer, Scene& scene, Renderer3D& renderer) {
        std::vector<uint32_t> gone;
        std::erase_if(objects, [&](const auto& o) {
            if (o.second.owner == peer) gone.push_back(o.second.entityId);
            return o.second.owner == peer;
        });
        for (const uint32_t entity : gone) destroy(entity, scene, renderer);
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
        endSession(); // leaving a previous session still notifies the game
        if (!transport->open(true)) {
            netLog("host(): could not bind any UDP port");
            return false;
        }
        pinValue = transport->newPin();
        hosting = true;
        myPeer = 0;
        st = NetState::Hosting;
        lastRegister = -1e9; // register with the rendezvous server right away
        rendezvousTried = false;
        netLog("hosting, PIN " + pinString());
        return true;
    }

    void join(const std::string& target) {
        endSession(); // leaving a previous session still notifies the game
        fail.clear();

        const bool digitsOnly =
            !target.empty() && target.size() <= 9 &&
            std::all_of(target.begin(), target.end(),
                        [](unsigned char c) { return std::isdigit(c); });

        if (target.empty()) {
            setFailed("nothing to join: enter a PIN or host:port");
            return;
        }
        if (!transport->open(false)) {
            setFailed("could not open a UDP socket");
            return;
        }

        searchStart = connectStart = transport->now();
        lastDiscover = lastLookup = lastJoin = 0;
        lookupFailed = false;
        haveHost = false;

        if (digitsOnly) {
            joinPin = uint32_t(std::strtoul(target.c_str(), nullptr, 10));
            st = NetState::Searching;
        } else {
            NetAddress ep;
            if (!transport->resolve(target, kGamePortFirst, ep)) {
                setFailed("cannot resolve \"" + target + "\"");
                return;
            }
            joinPin = 0; // direct join: the address itself is the secret
            hostFound(ep);
        }
    }

    void hostFound(const NetAddress& ep) {
        haveHost = true;
        hostLink = Link{};
        hostLink.addr = ep;
        hostLink.peer = 0;
        hostLink.lastRecv = transport->now();
        connectStart = transport->now();
        st = NetState::Connecting;
        sendJoin();
    }

    void sendJoin() {
        Writer w = packet(Join);
        w.u32(joinPin);
        w.str8("");
        sendTo(hostLink.addr, w.buf);
        lastJoin = transport->now();
    }

    void setFailed(const std::string& why) {
        transport->close();
        haveHost = false;
        st = NetState::Failed;
        fail = why;
        netLog("join failed: " + why);
    }

    void sayBye() {
        if (!transport->isOpen()) return;
        const Writer w = packet(Bye);
        for (int i = 0; i < 3; ++i) { // nobody is left to repeat a lost one
            for (auto& [k, l] : links) sendTo(l.addr, w.buf);
            if (haveHost && st == NetState::Connected) sendTo(hostLink.addr, w.buf);
        }
    }

    // Ends any session/attempt. Entity-side cleanup (despawning replicas,
    // resetting local netIds) needs the Scene and is deferred to update().
    void endSession() {
        sayBye();
        const bool wasInSession = st == NetState::Hosting || st == NetState::Connected;
        transport->close();
        links.clear();
        punchTargets.clear();
        haveHost = false;
        hostLink = Link{};
        knownPeers.clear();
        hosting = false;
        myPeer = 255;
        pinValue = 0;
        st = NetState::Idle;
        ++sessions;
        following.clear();
        switching = sceneMoved = sceneKnown = sceneComplete = false;
        if (wasInSession) pendingTeardown = true;
        if (wasInSession) notify("onDisconnected", net->onDisconnected);
    }

    void sessionLost(const std::string& why) {
        netLog("session lost: " + why);
        endSession();
    }

    // Runs deferred entity cleanup once update() has the scene again.
    void doTeardown(Scene& scene, Renderer3D& renderer) {
        pendingTeardown = false;
        std::vector<uint32_t> copies;
        scene.forAll<NetworkComponent>([&](Entity& e, NetworkComponent& nc) {
            if (nc.remote && !nc.placed) copies.push_back(e.id());
            nc.netId = 0; // the next session announces it again
            nc.remote = false;
        });
        for (const auto& [netId, o] : objects)
            for (const uint64_t uuid : o.frozen)
                if (Entity* e = scene.findByUuid(uuid))
                    if (auto* body = e->get<RigidBodyComponent>()) body->kinematic = false;
        objects.clear();
        for (const uint32_t entity : copies) destroy(entity, scene, renderer);
    }

    // ------------------------------------------------------------------ pump

    void pump(Scene& scene, Renderer3D& renderer) {
        NetAddress from;
        std::string packet;
        while (transport->isOpen() && transport->receive(from, packet)) {
            Reader r(packet.data(), packet.size());
            if (const int type = parseHeader(r); type >= 0)
                handlePacket(uint8_t(type), r, from, packet, scene, renderer);
        }
    }

    void handlePacket(uint8_t type, Reader& r, const NetAddress& from, const std::string& datagram,
                      Scene& scene, Renderer3D& renderer) {
        const double now = transport->now();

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
                acceptClient(from, scene, renderer);
                break;
            }
            case Welcome: {
                if (!haveHost || from != hostLink.addr) return;
                const uint8_t id = r.u8();
                if (!r.ok) return;
                hostLink.lastRecv = now;
                if (st == NetState::Connecting) {
                    myPeer = id;
                    knownPeers = {0};
                    st = NetState::Connected;
                    netLog("connected to " + from.str() + " as peer " + std::to_string(id));
                    notify("onConnected", net->onConnected);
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
                // Before the Welcome this is too early, and will be sent again.
                if (Link* l = linkFor(from); l && st != NetState::Connecting) {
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
                    for (auto& [k, other] : links)
                        if (&other != l) sendTo(other.addr, datagram);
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
                    if (r.ok) l->rttMs = float(uint32_t(uint32_t(now * 1000.0) - echoed));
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
                }
                if (!hosting || toPeer == Network::kAllPeers || toPeer == myPeer)
                    notify("onMessage", net->onMessage, src, channel, data);
                break;
            }
            case Bye: {
                if (hosting) {
                    if (auto it = links.find(from.key()); it != links.end())
                        clientLeft(it->second, "left", scene, renderer);
                } else if (haveHost && from == hostLink.addr) {
                    sessionLost("the host closed the session");
                }
                break;
            }
            // ---- rendezvous server replies ---------------------------------
            case RegisterOk: {
                if (!hosting) return;
                if (r.u8() == 1 && r.ok) { // PIN owned by someone else: pick another
                    pinValue = transport->newPin();
                    lastRegister = -1e9;
                    netLog("rendezvous PIN collision, new PIN " + pinString());
                }
                break;
            }
            case PeerInfo: {
                // ip/port arrive as the raw network-order values the server saw
                const uint32_t ip = r.u32();
                const uint16_t port = r.u16();
                const NetAddress ep{ip, port};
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

    Link* linkFor(const NetAddress& from) {
        if (hosting) {
            auto it = links.find(from.key());
            return it == links.end() ? nullptr : &it->second;
        }
        return (haveHost && from == hostLink.addr) ? &hostLink : nullptr;
    }

    void acceptClient(const NetAddress& from, Scene& scene, Renderer3D& renderer) {
        replicate(scene, renderer); // what the others know is what the newcomer gets
        Link l;
        l.addr = from;
        l.peer = nextPeerId();
        l.lastRecv = transport->now();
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
        if (!scenePath.empty()) queueReliable(stored, myPeer, encodeScene());
        for (auto& [netId, o] : objects) {
            queueReliable(stored, o.owner, encodeSpawn(netId, o, scene, renderer));
            if (o.placed) queueReliable(stored, o.owner, encodeSynced(netId, *scene.find(o.entityId)));
        }
        queueReliable(stored, myPeer, std::string(1, char(InReady)));

        notify("onPeerJoined", net->onPeerJoined, stored.peer);
    }

    void clientLeft(Link& l, const std::string& why, Scene& scene, Renderer3D& renderer) {
        const uint8_t gone = l.peer;
        netLog("peer " + std::to_string(gone) + " " + why);
        links.erase(l.addr.key()); // l is dangling from here on
        for (auto& [k, other] : links)
            queueReliable(other, myPeer, encodePeerEvent(InPeerLeft, gone));
        despawnOwnedBy(gone, scene, renderer);
        notify("onPeerLeft", net->onPeerLeft, gone);
    }

    // ---------------------------------------------------------------- ticking

    void tick(Scene& scene, Renderer3D& renderer) {
        const double now = transport->now();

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
                transport->broadcast(w.buf);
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
                    w.u32(uint32_t(now * 1000.0));
                    sendTo(l.addr, w.buf);
                    l.lastPing = now;
                }
                if (now - l.lastRecv > kPeerTimeout) dead.push_back(k);
            }
            for (const uint64_t k : dead)
                if (auto it = links.find(k); it != links.end())
                    clientLeft(it->second, "timed out", scene, renderer);
        }

        if (st == NetState::Connected) {
            pumpReliable(hostLink, now);
            if (now - hostLink.lastPing > kPingEvery) {
                Writer w = packet(Ping);
                w.u32(uint32_t(now * 1000.0));
                sendTo(hostLink.addr, w.buf);
                hostLink.lastPing = now;
            }
            if (now - hostLink.lastRecv > kPeerTimeout) {
                sessionLost("lost the connection to the host");
                return;
            }
        }

        if (st == NetState::Hosting || st == NetState::Connected) {
            replicate(scene, renderer);
            if (now - lastStateSend > kStateEvery) {
                sendSynced(scene);
                sendStates(scene);
                lastStateSend = now;
            }
        }
    }

    // Announces new local networked entities, despawns removed ones.
    void replicate(Scene& scene, Renderer3D& renderer) {
        const bool moved = std::exchange(sceneMoved, false) && !scenePath.empty();
        if (moved) broadcastReliable(encodeScene(), myPeer);

        for (auto it = objects.begin(); it != objects.end();) {
            const NetObject& o = it->second;
            const Entity* e = scene.find(o.entityId);
            if (!o.entityId || (e && e->has<NetworkComponent>())) {
                ++it;
                continue;
            }
            if (o.owner == myPeer) broadcastReliable(encodeDespawn(it->first), myPeer);
            else warn("An entity of player " + std::to_string(o.owner) +
                      " was destroyed here. Only its owner can do that, use request().");
            it = objects.erase(it);
        }

        std::vector<uint32_t> missing;
        scene.forAll<NetworkComponent>([&](Entity& e, NetworkComponent& nc) {
            if (nc.netId) return;
            if (nc.placed && !hosting) {
                nc.remote = true;
                if (sceneComplete && !switching) missing.push_back(e.id());
                return;
            }
            if (!nc.placed) detachParts(e, e.uuid());
            nc.netId = (uint32_t(myPeer) << 24) | (nextObjSerial++ & 0xFFFFFFu);
            nc.owner = myPeer;
            NetObject o;
            o.owner = myPeer;
            o.placed = nc.placed;
            o.uuid = e.uuid();
            o.entityId = e.id();
            forEachSynced(e, [&](const std::string& key, std::string value) { o.synced[key] = std::move(value); });
            broadcastReliable(encodeSpawn(nc.netId, o, scene, renderer), myPeer);
            if (o.placed) broadcastReliable(encodeSynced(nc.netId, e), myPeer);
            objects[nc.netId] = std::move(o);
        });
        // The host no longer has these, so they were collected or destroyed.
        for (const uint32_t entity : missing) destroy(entity, scene, renderer);
        if (moved) broadcastReliable(std::string(1, char(InReady)), myPeer);
    }

    // Script values that changed since they were last sent.
    void sendSynced(Scene& scene) {
        for (auto& [netId, o] : objects) {
            Entity* e = o.owner == myPeer ? scene.find(o.entityId) : nullptr;
            if (!e) continue;
            if (const std::string changes = encodeSynced(netId, *e, &o.synced); !changes.empty())
                broadcastReliable(changes, myPeer);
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
            const Transform t = poseOf(*e, o.placed);
            mine.push_back({netId, t.position, t.rotation, t.scale});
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

    // ------------------------------------------------------------- public api

    void update(Scene& scene, Renderer3D& renderer, float dt) {
        idle = false;
        if (pendingTeardown) doTeardown(scene, renderer);
        if (!switching)
            for (auto it = objects.begin(); it != objects.end();) {
                const auto next = std::next(it);
                if (!it->second.entityId) build(it, scene, renderer);
                it = next;
            }
        if (transport->isOpen()) {
            pump(scene, renderer);
            tick(scene, renderer);
        }
        smooth(scene, dt);
    }

    void sceneLoaded(Scene& scene, const std::string& file) {
        scene.forAll<NetworkComponent>([](Entity&, NetworkComponent& nc) { nc.placed = true; });
        scenePath = file;
        switching = false;
        // The players' own entities go with the old scene.
        if (hosting) std::erase_if(objects, [&](const auto& o) { return o.second.owner != myPeer; });
        sceneMoved = hosting;
    }

    void request(Entity& target, const std::string& what) {
        const NetworkComponent* shared = nullptr;
        for (const Entity* e = &target; e && !shared; e = e->parent()) shared = e->get<NetworkComponent>();
        if (!shared || !shared->remote) {
            requests.push_back({net->peerId(), target.uuid(), what});
            return;
        }
        Writer w;
        w.u8(InRequest);
        w.u8(shared->owner);
        w.u64(target.uuid());
        w.raw(what.data(), what.size());
        if (Link* l = hosting ? linkByPeer(shared->owner) : &hostLink) queueReliable(*l, myPeer, w.buf);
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

void Network::setTransport(std::unique_ptr<NetTransport> transport) {
    impl_->endSession();
    impl_->transport = std::move(transport);
}

bool Network::host() { return impl_->host(); }
void Network::join(const std::string& pinOrAddress) { impl_->join(pinOrAddress); }
void Network::disconnect() { impl_->endSession(); }

void Network::setRendezvous(const std::string& address) {
    impl_->rendezvousSpec = address;
    impl_->rendezvousEp = NetAddress{};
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
void Network::sceneLoaded(Scene& scene, const std::string& file) { impl_->sceneLoaded(scene, file); }
std::string Network::takeScene() { return std::exchange(impl_->following, {}); }
std::vector<NetRequest> Network::takeRequests() { return std::exchange(impl_->requests, {}); }
void Network::request(Entity& target, const std::string& what) { impl_->request(target, what); }

void Network::clearCallbacks() {
    onMessage = nullptr;
    onPeerJoined = onPeerLeft = nullptr;
    onConnected = onDisconnected = nullptr;
}

} // namespace vke
