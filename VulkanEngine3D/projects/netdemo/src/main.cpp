// netdemo — the two-player (up to eight) multiplayer sample.
//
// Run ./build/netdemo on two PCs. One clicks "Host Game" and reads the PIN
// out loud; the other types it and clicks Join. Same network: that's all.
// Across the internet, run ./build/vke-rendezvous on a public machine and
// start the demo on both PCs with VKE_RENDEZVOUS=that.machine — or skip all
// of it and join the host's ip:port directly (router port-forward needed).
//
// Everything multiplayer in here is those three calls: network().host(),
// network().join(text), and adding a NetworkComponent to the player cube —
// spawning, movement sync and cleanup replicate automatically.

#include <vke/Keys.hpp>
#include <vke/vke.hpp>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <string>

namespace {

// One distinct cube color per peer id.
constexpr glm::vec4 kPlayerColors[8] = {
    {0.90f, 0.35f, 0.20f, 1.0f}, {0.25f, 0.55f, 0.95f, 1.0f},
    {0.30f, 0.80f, 0.40f, 1.0f}, {0.95f, 0.80f, 0.25f, 1.0f},
    {0.75f, 0.35f, 0.90f, 1.0f}, {0.25f, 0.85f, 0.85f, 1.0f},
    {0.95f, 0.50f, 0.75f, 1.0f}, {0.85f, 0.85f, 0.85f, 1.0f},
};

} // namespace

class NetDemo : public vke::Application {
public:
    using vke::Application::Application;

private:
    void onStart() override {
        auto& ground = scene().createEntity("Ground");
        ground.transform().scale = {18.0f, 1.0f, 18.0f};
        auto& gm = ground.add<vke::MeshRendererComponent>();
        gm.mesh = renderer().primitive(vke::Primitive::Plane);
        gm.material.albedo = {0.42f, 0.45f, 0.48f, 1.0f};
        gm.material.specular = 0.15f;

        auto& sun = scene().createEntity("Sun");
        sun.transform().rotation = {-55.0f, 30.0f, 0.0f};
        auto& light = sun.add<vke::LightComponent>();
        light.type = vke::LightComponent::Type::Directional;
        light.color = {1.0f, 0.96f, 0.9f};

        auto& cam = scene().createEntity("Camera");
        cam.transform().position = {0.0f, 11.0f, 13.0f};
        cam.transform().rotation = {-40.0f, 0.0f, 0.0f};
        cam.add<vke::CameraComponent>();

        // The host never gets onConnected (it *is* the session), so its cube
        // spawns right after host(); clients spawn theirs on the handshake.
        network().onConnected = [this] { spawnMyCube(); };
    }

    void spawnMyCube() {
        if (cubeId_ != 0 && scene().find(cubeId_)) return; // still around from a previous session
        const uint8_t id = network().peerId();

        auto& e = scene().createEntity("Player " + std::to_string(id));
        e.transform().position = {float(id % 4) * 2.0f - 3.0f, 0.5f,
                                  float(id / 4) * 2.0f - 1.0f};
        auto& mr = e.add<vke::MeshRendererComponent>();
        mr.mesh = renderer().primitive(vke::Primitive::Cube);
        mr.material.albedo = kPlayerColors[id % 8];
        mr.material.shininess = 48.0f;

        // Mesh and material are set: now it can be announced to the session.
        e.add<vke::NetworkComponent>();
        cubeId_ = e.id();
    }

    void onUpdate(float dt) override {
        if (!network().inSession() || cubeId_ == 0) return;
        vke::Entity* e = scene().find(cubeId_);
        if (!e) return;
        if (ImGui::GetIO().WantCaptureKeyboard) return; // typing a PIN

        glm::vec3 move{0.0f};
        if (window().keyDown(vke::Key::W)) move.z -= 1.0f;
        if (window().keyDown(vke::Key::S)) move.z += 1.0f;
        if (window().keyDown(vke::Key::A)) move.x -= 1.0f;
        if (window().keyDown(vke::Key::D)) move.x += 1.0f;
        if (window().keyDown(vke::Key::Q)) move.y -= 1.0f;
        if (window().keyDown(vke::Key::E)) move.y += 1.0f;
        if (move == glm::vec3{0.0f}) return;

        const float speed = window().keyDown(vke::Key::LeftShift) ? 9.0f : 4.5f;
        auto& t = e->transform();
        t.position += glm::normalize(move) * speed * dt;
        t.position.x = glm::clamp(t.position.x, -8.5f, 8.5f);
        t.position.z = glm::clamp(t.position.z, -8.5f, 8.5f);
        t.position.y = glm::clamp(t.position.y, 0.5f, 6.0f);
        t.rotation.y += 40.0f * dt; // a little spin so even idle cubes look alive
    }

    void onGui() override {
        vke::Network& net = network();
        ImGui::SetNextWindowPos({20.0f, 20.0f}, ImGuiCond_FirstUseEver);
        ImGui::Begin("Multiplayer", nullptr, ImGuiWindowFlags_AlwaysAutoResize);

        switch (net.state()) {
            case vke::NetState::Idle:
            case vke::NetState::Failed: {
                if (net.state() == vke::NetState::Failed) {
                    ImGui::TextColored({0.95f, 0.5f, 0.4f, 1.0f}, "Join failed: %s",
                                       net.failReason().c_str());
                    ImGui::Separator();
                }
                if (ImGui::Button("Host Game", {220.0f, 0.0f}))
                    if (net.host()) spawnMyCube();

                ImGui::SetNextItemWidth(140.0f);
                ImGui::InputTextWithHint("##join", "PIN or host:port", &joinText_);
                ImGui::SameLine();
                if (ImGui::Button("Join", {72.0f, 0.0f})) net.join(joinText_);

                if (net.rendezvous().empty())
                    ImGui::TextDisabled("LAN PINs only. For internet play set\n"
                                        "$VKE_RENDEZVOUS or join by host:port.");
                else
                    ImGui::TextDisabled("rendezvous: %s", net.rendezvous().c_str());
                break;
            }
            case vke::NetState::Searching:
            case vke::NetState::Connecting: {
                ImGui::Text(net.state() == vke::NetState::Searching
                                ? "Searching for the host..."
                                : "Host found, connecting...");
                if (ImGui::Button("Cancel", {220.0f, 0.0f})) net.disconnect();
                break;
            }
            case vke::NetState::Hosting: {
                ImGui::Text("You are hosting.");
                ImGui::Text("PIN:");
                ImGui::SameLine();
                ImGui::TextColored({0.4f, 0.9f, 0.5f, 1.0f}, "%s", net.pin().c_str());
                listPeers(net);
                if (ImGui::Button("Stop Hosting", {220.0f, 0.0f})) net.disconnect();
                break;
            }
            case vke::NetState::Connected: {
                ImGui::Text("Connected as peer %u  (%.0f ms)", unsigned(net.peerId()),
                            double(net.rttMs(0)));
                listPeers(net);
                if (ImGui::Button("Leave", {220.0f, 0.0f})) net.disconnect();
                break;
            }
        }

        ImGui::Separator();
        ImGui::TextDisabled("WASD move - QE up/down - Shift fast");
        ImGui::End();
    }

    void listPeers(vke::Network& net) {
        const std::vector<uint8_t> others = net.peers();
        if (others.empty()) {
            ImGui::TextDisabled("Nobody else here yet.");
            return;
        }
        for (const uint8_t p : others) {
            if (net.isHost())
                ImGui::BulletText("peer %u  (%.0f ms)", unsigned(p), double(net.rttMs(p)));
            else
                ImGui::BulletText("peer %u%s", unsigned(p), p == 0 ? " (host)" : "");
        }
    }

    uint32_t cubeId_ = 0;
    std::string joinText_;
};

int main() {
    vke::AppConfig cfg;
    cfg.title = "VKE Net Demo";
    cfg.width = 1280;
    cfg.height = 720;
    cfg.editor = false;
    cfg.gui = true; // ImGui for the host/join menu, no editor panels
    cfg.mode = vke::RenderMode::Continuous;

    NetDemo app(cfg);
    app.run();
    return 0;
}
