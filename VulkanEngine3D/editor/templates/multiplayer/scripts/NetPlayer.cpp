#include <vke/Keys.hpp>
#include <vke/Network.hpp>
#include <vke/Renderer3D.hpp>
#include <vke/Script.hpp>

#include <cstdio>
#include <string>

// Peer-to-peer multiplayer in one script (it sits on the "Network" entity).
//
// Machine 1: leave `host` ticked and press Play — the 6-digit PIN prints to
// the terminal that launched the editor. Machine 2 (same network): untick
// `host`, type the PIN into `joinPin`, press Play. Each player gets a colored
// cube; WASD moves yours and everyone sees it (that's the NetworkComponent
// doing the syncing). For internet play run ./build/vke-rendezvous on a
// public machine and put its address into `rendezvous` on both ends.
class NetPlayer : public vke::Script {
public:
    bool host = true;
    std::string joinPin;    // 6-digit PIN, or "ip:port" for a direct join
    std::string rendezvous; // "host[:port]" of a vke-rendezvous server, or empty
    float moveSpeed = 4.5f;

    void onStart() override {
        if (!rendezvous.empty()) network().setRendezvous(rendezvous);
        if (host) {
            if (network().host())
                std::fprintf(stderr, "[game] hosting — friends join with PIN %s\n",
                             network().pin().c_str());
        } else {
            network().join(joinPin);
            std::fprintf(stderr, "[game] joining \"%s\"...\n", joinPin.c_str());
        }
    }

    void onUpdate(float dt) override {
        vke::Network& net = network();
        if (!net.inSession()) {
            if (net.state() == vke::NetState::Failed && !failLogged_) {
                std::fprintf(stderr, "[game] join failed: %s\n", net.failReason().c_str());
                failLogged_ = true;
            }
            return;
        }
        if (cubeId_ == 0) spawnMyCube();

        vke::Entity* cube = scene().find(cubeId_);
        if (!cube) return;
        glm::vec3 move{0.0f};
        if (keyDown(vke::Key::W)) move.z -= 1.0f;
        if (keyDown(vke::Key::S)) move.z += 1.0f;
        if (keyDown(vke::Key::A)) move.x -= 1.0f;
        if (keyDown(vke::Key::D)) move.x += 1.0f;
        if (glm::length(move) < 0.001f) return;

        auto& t = cube->transform();
        t.position += glm::normalize(move) * moveSpeed * dt;
        t.position.x = glm::clamp(t.position.x, -8.5f, 8.5f);
        t.position.z = glm::clamp(t.position.z, -8.5f, 8.5f);
    }

    void onDestroy() override { network().disconnect(); }

private:
    void spawnMyCube() {
        static const glm::vec4 colors[8] = {
            {0.90f, 0.35f, 0.20f, 1.0f}, {0.25f, 0.55f, 0.95f, 1.0f},
            {0.30f, 0.80f, 0.40f, 1.0f}, {0.95f, 0.80f, 0.25f, 1.0f},
            {0.75f, 0.35f, 0.90f, 1.0f}, {0.25f, 0.85f, 0.85f, 1.0f},
            {0.95f, 0.50f, 0.75f, 1.0f}, {0.85f, 0.85f, 0.85f, 1.0f},
        };
        const uint8_t id = network().peerId();

        auto& e = scene().createEntity("Player " + std::to_string(id));
        e.transform().position = {float(id % 4) * 2.0f - 3.0f, 0.5f,
                                  float(id / 4) * 2.0f - 1.0f};
        auto& mr = e.add<vke::MeshRendererComponent>();
        mr.mesh = renderer().primitive(vke::Primitive::Cube);
        mr.material.albedo = colors[id % 8];
        mr.material.shininess = 48.0f;

        e.add<vke::NetworkComponent>(); // mesh + material set: announce it
        cubeId_ = e.id();
    }

    uint32_t cubeId_ = 0;
    bool failLogged_ = false;

    VKE_SCRIPT(NetPlayer, VKE_PROPERTY(host), VKE_PROPERTY(joinPin),
               VKE_PROPERTY(rendezvous), VKE_PROPERTY(moveSpeed))
};
