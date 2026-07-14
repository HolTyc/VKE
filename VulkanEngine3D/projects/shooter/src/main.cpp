// VKE Skirmish — a peer-to-peer first-person arena shooter.
//
// One player hosts (their PC is the server) and reads the 6-digit PIN out
// loud; up to 7 others join — same LAN works out of the box, internet play
// via ./build/vke-rendezvous + $VKE_RENDEZVOUS, or a direct host:port join.
// Free-for-all, first to 10 kills wins the round, then everything resets.
//
// How the multiplayer works on top of the engine:
//   * Each player owns ONE networked entity: an invisible "player" anchor
//     (feet + 0.55, yaw only) the engine replicates automatically. Every
//     peer dresses the anchors it sees with a local animated KayKit
//     character (Characters.hpp — engine skinned-mesh pipeline), driven by
//     watching how the anchor moves; nothing about the visuals is networked.
//   * Bolts are networked entities too, from a per-player pool: firing
//     teleports a pooled bolt to the muzzle (a >8-unit jump snaps on remote
//     peers, so reuse looks like a fresh shot) and "despawning" parks it in
//     a graveyard below the map. Nothing is created or destroyed mid-match,
//     which also avoids renderer().waitIdle() hitches.
//   * Damage is message-based (Protocol.hpp): the shooter detects the hit
//     against the replica it sees (favor-the-shooter) and sends Hit to the
//     victim only; the victim applies it to its own health and broadcasts
//     Death. Every peer folds the same Death stream into the same
//     scoreboard, so the round state agrees everywhere without a referee.
//   * Late joiners get the world from the engine and the scores from the
//     host (ChanScores snapshot on peer join).
//
// Movement (Movement.hpp) is AABB-vs-map with a step-up assist for stairs;
// the arena (Map.hpp) is pure data; sounds (Sfx.*) are synthesized, no
// assets. HUD and menus are ImGui via onGui().

#include "Bake.hpp"
#include "Characters.hpp"
#include "Map.hpp"
#include "Movement.hpp"
#include "Protocol.hpp"
#include "Sfx.hpp"

#include <vke/Keys.hpp>
#include <vke/vke.hpp>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr int   kKillTarget   = 10;
constexpr int   kMaxHp        = 100;
constexpr int   kBoltDamage   = 25;
constexpr float kRespawnDelay = 3.0f;
constexpr float kProtectTime  = 1.2f;  // spawn shield: incoming hits ignored
constexpr float kBannerTime   = 5.0f;  // winner banner before the round resets

constexpr float kFireInterval = 0.16f; // hold-to-fire rate (LMB blaster)
constexpr float kBoltSpeed    = 26.0f;
constexpr float kBoltLife     = 1.3f;  // ~34 units of range
constexpr int   kBoltPool     = 16;

// Heavy shot (RMB): same mechanics, slow and hard-hitting. Two hits kill.
constexpr float kHeavyInterval = 1.0f;
constexpr float kHeavySpeed    = 18.0f; // dodgeable at range
constexpr float kHeavyLife     = 1.7f;  // ~31 units
constexpr int   kHeavyDamage   = 60;
constexpr int   kHeavyPool     = 6;

constexpr float kMouseSens = 0.09f; // degrees per pixel

// Parked (dead/pooled) things live here, far under the arena. Teleports of
// more than 8 units snap on remote peers instead of smoothing.
constexpr glm::vec3 kGraveyard{-100.0f, -60.0f, -100.0f};

// One distinct color per peer id (matches netdemo's palette).
constexpr glm::vec4 kPlayerColors[8] = {
    {0.90f, 0.35f, 0.20f, 1.0f}, {0.25f, 0.55f, 0.95f, 1.0f},
    {0.30f, 0.80f, 0.40f, 1.0f}, {0.95f, 0.80f, 0.25f, 1.0f},
    {0.75f, 0.35f, 0.90f, 1.0f}, {0.25f, 0.85f, 0.85f, 1.0f},
    {0.95f, 0.50f, 0.75f, 1.0f}, {0.85f, 0.85f, 0.85f, 1.0f},
};

ImU32 colorU32(uint8_t peer, float alpha = 1.0f) {
    const glm::vec4& c = kPlayerColors[peer % 8];
    return IM_COL32(int(c.r * 255), int(c.g * 255), int(c.b * 255), int(alpha * 255));
}

std::string peerName(uint8_t id) { return "P" + std::to_string(unsigned(id)); }

} // namespace

class ShooterGame : public vke::Application {
public:
    using vke::Application::Application;

private:
    // ---- setup ---------------------------------------------------------

    void onStart() override {
        using namespace vke;

        renderer().ambientLight = {0.115f, 0.13f, 0.17f}; // dusk-sky bounce
        renderer().clearColor   = {0.050f, 0.065f, 0.10f, 1.0f}; // behind the dome


        // The 9 KayKit player characters (all peers must ship the same
        // assets — they arrive with the build, like the map).
        characters_.load(renderer(), sh::kHeight);

        // Arena surfaces sample tileable textures through the "level" shader
        // (world-space box mapping — UVs in world units, no stretching on
        // scaled cubes). params.z carries tiles-per-world-unit. Normal and
        // specular maps are baked from the photos at startup (Bake.hpp), so
        // every surface gets per-texel relief and shine for free.
        renderer().registerShader("level", "shaders/shooter/level.vert.spv",
                                  "shaders/shooter/level.frag.spv");

        // Sky dome: a huge sphere shaded by view direction only (sky.frag —
        // dusk gradient + sun disc + stars; the sun is read from the UBO's
        // directional light so it tracks the scene sun). We render its inside
        // faces because back-face culling is off; radius 150 stays within the
        // 200 far plane from anywhere a camera can be.
        renderer().registerShader("sky", "shaders/shooter/sky.vert.spv",
                                  "shaders/shooter/sky.frag.spv");
        auto& sky = scene().createEntity("sky");
        sky.transform().scale = glm::vec3(300.0f);
        auto& skyMr = sky.add<MeshRendererComponent>();
        skyMr.mesh = renderer().primitive(Primitive::Sphere);
        skyMr.material.shader = "sky";
        skyMr.castsShadows = false;
        skyMr.receivesShadows = false;
        struct MatDef {
            std::shared_ptr<Texture> tex;
            float tiling = 1.0f;
            sh::BakedMaps maps;
            float bumpStrength = 1.0f;
        };
        MatDef mats[5];
        // bake args: slope scale, then the luminance window -> specular 0..1.
        mats[sh::MatGround] = {renderer().loadTexture("shooter/textures/ground.jpg"), 0.30f,
                               sh::bakeMaps(renderer(), "shooter/textures/ground.jpg",
                                            5.0f, 0.15f, 0.85f), 1.0f};
        mats[sh::MatWall]   = {renderer().loadTexture("shooter/textures/wall.jpg"), 0.32f,
                               sh::bakeMaps(renderer(), "shooter/textures/wall.jpg",
                                            3.2f, 0.20f, 0.90f), 0.85f};
        mats[sh::MatWood]   = {renderer().loadTexture("shooter/textures/wood.jpg"), 0.55f,
                               sh::bakeMaps(renderer(), "shooter/textures/wood.jpg",
                                            3.5f, 0.25f, 0.80f), 0.8f};
        mats[sh::MatMetal]  = {renderer().loadTexture("shooter/textures/metal.jpg"), 0.45f,
                               sh::bakeMaps(renderer(), "shooter/textures/metal.jpg",
                                            3.0f, 0.10f, 0.70f), 0.7f};

        map_ = sh::buildMap();
        for (const sh::Box& b : map_.boxes) {
            auto& e = scene().createEntity("map");
            e.transform().position = b.pos;
            e.transform().scale    = b.scale;
            auto& mr = e.add<MeshRendererComponent>();
            mr.mesh = renderer().primitive(Primitive::Cube);
            mr.material.albedo    = b.color;
            mr.material.shininess = b.shininess;
            mr.material.specular  = b.specular;
            mr.material.emissive  = b.emissive;
            mr.material.emissiveIntensity = b.emissivePower;
            // Non-solid boxes are thin emissive trim, not world occluders.
            mr.castsShadows = b.solid;
            mr.receivesShadows = b.solid;
            if (b.mat != sh::MatPlain) {
                mr.material.shader      = "level";
                mr.material.texture     = mats[b.mat].tex;
                mr.material.uvScale     = mats[b.mat].tiling;
                mr.material.normalMap   = mats[b.mat].maps.normal;
                mr.material.specularMap = mats[b.mat].maps.specular;
                mr.material.normalStrength = mats[b.mat].bumpStrength;
            }
        }
        // Cover props: KayKit dungeon models with AABB colliders (already in
        // map_.solids, so movement, bolts and nameplate occlusion see them).
        for (const sh::Prop& p : map_.props) {
            auto& e = scene().createEntity("prop");
            e.transform().position = p.pos;
            e.transform().rotation = {0.0f, p.yawDeg, 0.0f};
            e.transform().scale    = glm::vec3(p.scale);
            auto& mr = e.add<MeshRendererComponent>();
            mr.mesh = renderer().loadModel(p.model);
            mr.material.albedo    = {1.0f, 1.0f, 1.0f, 1.0f};
            mr.material.shininess = 16.0f;
            mr.material.specular  = 0.12f;
        }

        // Lights: warm sun + cool corner points + an orange glow under the
        // deck + the muzzle flash = 7 of the engine's 8-light budget. Every
        // point light gets a small emissive orb so the glow has a visible
        // source (purely cosmetic — no collider, not networked).
        auto orb = [this](const glm::vec3& pos, const glm::vec3& color, float power,
                          float radius) {
            auto& e = scene().createEntity("lamp");
            e.transform().position = pos;
            e.transform().scale = glm::vec3(radius);
            auto& mr = e.add<vke::MeshRendererComponent>();
            mr.mesh = renderer().primitive(vke::Primitive::Sphere);
            mr.material.albedo = glm::vec4(color * 0.2f, 1.0f); // glow does the work
            mr.material.specular = 0.0f;
            mr.material.emissive = color;
            mr.material.emissiveIntensity = power;
            mr.castsShadows = false;
            mr.receivesShadows = false;
        };

        auto& sun = scene().createEntity("sun");
        sun.transform().rotation = {-52.0f, 38.0f, 0.0f};
        auto& sl = sun.add<LightComponent>();
        sl.type = LightComponent::Type::Directional;
        sl.color = {1.0f, 0.95f, 0.85f};
        sl.intensity = 0.9f;
        sl.castsShadows = true;
        sl.shadowDistance = 55.0f;
        sl.shadowBias = 0.0006f;
        sl.shadowNormalBias = 0.02f;

        for (int sx : {-1, 1})
            for (int sz : {-1, 1}) {
                auto& lamp = scene().createEntity("cornerlight");
                lamp.transform().position = {15.0f * sx, 5.2f, 15.0f * sz};
                auto& l = lamp.add<LightComponent>();
                l.color = {0.45f, 0.60f, 0.95f};
                l.intensity = 1.1f;
                l.range = 13.0f;
                l.castsShadows = false;
                orb({15.0f * sx, 5.2f, 15.0f * sz}, {0.55f, 0.70f, 1.0f}, 2.2f, 0.34f);
            }
        auto& underDeck = scene().createEntity("decklight");
        underDeck.transform().position = {0.0f, 2.3f, 0.0f};
        auto& dl = underDeck.add<LightComponent>();
        dl.color = {1.0f, 0.60f, 0.25f};
        dl.intensity = 1.3f;
        dl.range = 9.0f;
        dl.castsShadows = false;
        // Lantern hangs just under the deck slab, above head height.
        orb({0.0f, 2.5f, 0.0f}, {1.0f, 0.58f, 0.24f}, 2.4f, 0.26f);

        auto& cam = scene().createEntity("eye");
        cam.transform().position = {0.0f, 9.0f, 26.0f}; // menu view of the arena
        cam.transform().rotation = {-16.0f, 0.0f, 0.0f};
        auto& cc = cam.add<CameraComponent>();
        cc.fov = 75.0f;
        cc.nearClip = 0.1f;
        cc.farClip = 200.0f;
        camId_ = cam.id();

        // Local-only viewmodel: a Kenney blaster, parked until playing.
        auto& gun = scene().createEntity("gun");
        auto& gm = gun.add<MeshRendererComponent>();
        gm.mesh = renderer().loadModel("shooter/models/kenney/blaster-n.glb");
        gm.material.albedo = {1.0f, 1.0f, 1.0f, 1.0f};
        gm.material.shininess = 48.0f;
        gm.material.specular = 0.45f;
        gm.castsShadows = false;
        gm.receivesShadows = false;
        gun.transform().position = kGraveyard;
        gun.transform().scale = glm::vec3(0.85f);
        gunId_ = gun.id();

        // Warm the mesh cache so the first shot of each kind doesn't touch
        // disk mid-match (the bolt pools create their entities lazily).
        renderer().loadModel("shooter/models/bolt.obj");
        renderer().loadModel("shooter/models/shell.obj");

        auto& flash = scene().createEntity("muzzlelight");
        flash.transform().position = kGraveyard;
        auto& fl = flash.add<LightComponent>();
        fl.color = {1.0f, 0.70f, 0.35f};
        fl.intensity = 0.0f;
        fl.range = 7.0f;
        fl.castsShadows = false;
        muzzleLightId_ = flash.id();

        ImGui::GetIO().FontGlobalScale =
            std::max(1.0f, window().framebufferExtent().height / 1080.0f);

        sfx_.start(); // silently absent if no audio device

        network().onConnected = [this] { spawnAvatar(); };
        network().onPeerJoined = [this](uint8_t id) {
            toast(peerName(id) + " joined", colorU32(id));
            sfx_.play(sh::Sound::Join, 0.7f);
            scores_[id]; // ensure a row
            if (network().isHost()) {
                sh::ScoresMsg snap;
                snap.roundOver = roundOver_;
                snap.winner = winner_;
                for (const auto& [peer, row] : scores_)
                    snap.rows.push_back({peer, uint8_t(std::min(row.kills, 255)),
                                         uint8_t(std::min(row.deaths, 255))});
                network().send(sh::kChanScores, sh::encode(snap), true, id);
            }
        };
        network().onPeerLeft = [this](uint8_t id) {
            toast(peerName(id) + " left", colorU32(id));
            sfx_.play(sh::Sound::Leave, 0.7f);
            scores_.erase(id);
        };
        network().onDisconnected = [this] { endSession(); };
        network().onMessage = [this](uint8_t from, uint8_t chan, const std::string& data) {
            onNetMessage(from, chan, data);
        };

        // Dev hooks (used by scripted smoke tests): auto-host / auto-join a
        // session at startup instead of clicking the menu.
        if (std::getenv("SHOOTER_HOST")) {
            if (network().host()) spawnAvatar();
        } else if (const char* join = std::getenv("SHOOTER_JOIN")) {
            network().join(join);
        }
    }

    // ---- session lifecycle ----------------------------------------------

    void spawnAvatar() {
        using namespace vke;
        if (bodyId_ != 0 && scene().find(bodyId_)) return;
        const uint8_t id = network().peerId();
        size_t spawnIdx = id % map_.spawns.size();
        if (const char* fixed = std::getenv("SHOOTER_SPAWN")) // dev hook
            spawnIdx = std::atoi(fixed) % map_.spawns.size();
        const sh::SpawnPoint& sp = map_.spawns[spawnIdx];
        me_ = {};
        me_.feet = sp.feet;
        yaw_ = sp.yawDeg;
        pitch_ = 0.0f;

        // The networked avatar is an invisible transform-only anchor (no
        // MeshRenderer, so replicas spawn without one). Every peer — us
        // included, for peers looking at us — dresses the anchors it sees
        // with a local animated character puppet (Characters.hpp). Position
        // keeps the old body convention (feet + 0.55) so remote hit tests
        // and nameplates are unchanged.
        auto& body = scene().createEntity("player");
        body.transform().position = me_.feet + glm::vec3(0, 0.55f, 0);
        body.add<NetworkComponent>();
        bodyId_ = body.id();

        // The viewmodel carries a hint of your color.
        if (auto* gun = scene().find(gunId_))
            if (auto* mr = gun->get<MeshRendererComponent>())
                mr->material.albedo =
                    glm::mix(glm::vec4(1.0f), kPlayerColors[id % 8], 0.22f);

        hp_ = kMaxHp;
        dead_ = false;
        protectUntil_ = time_ + kProtectTime;
        scores_[id];
        sessionActive_ = true;
    }

    void endSession() {
        if (!sessionActive_ && bodyId_ == 0) return;
        renderer().waitIdle(); // everything below was drawn recently
        auto destroy = [this](uint32_t& id) {
            if (id != 0) scene().destroyEntity(id);
            id = 0;
        };
        destroy(bodyId_);
        characters_.reset(scene());
        for (Bolt& b : bolts_) destroy(b.entity);
        bolts_.clear();
        remoteBoltPrev_.clear();
        scores_.clear();
        feed_.clear();
        hp_ = kMaxHp;
        dead_ = false;
        roundOver_ = false;
        menuOpen_ = false;
        sessionActive_ = false;
        if (auto* cam = scene().find(camId_)) { // back to the menu vantage
            cam->transform().position = {0.0f, 9.0f, 26.0f};
            cam->transform().rotation = {-16.0f, 0.0f, 0.0f};
        }
    }

    // ---- net messages ----------------------------------------------------

    void onNetMessage(uint8_t from, uint8_t chan, const std::string& data) {
        if (chan == sh::kChanHit) {
            sh::HitMsg m;
            if (!sh::decode(data, m) || m.victim != network().peerId()) return;
            if (dead_ || time_ < protectUntil_ || roundOver_) return;
            hp_ -= m.damage;
            damageFlash_ = 1.0f;
            sfx_.play(sh::Sound::Hurt);
            if (hp_ <= 0) die(m.shooter);
        } else if (chan == sh::kChanDeath) {
            sh::DeathMsg m;
            if (!sh::decode(data, m)) return;
            if (m.victim == network().peerId()) return; // we announced our own
            applyDeath(m.victim, m.killer);
        } else if (chan == sh::kChanScores && from == 0) {
            sh::ScoresMsg m;
            if (!sh::decode(data, m)) return;
            scores_.clear();
            for (const sh::ScoreRow& r : m.rows) scores_[r.peer] = {r.kills, r.deaths};
            roundOver_ = m.roundOver;
            winner_ = m.winner;
            if (roundOver_) roundEndAt_ = time_; // banner now, reset in kBannerTime
        }
    }

    void die(uint8_t killer) {
        dead_ = true;
        hp_ = 0;
        respawnAt_ = time_ + kRespawnDelay;
        deathEye_ = me_.feet + glm::vec3(0, sh::kEyeHeight, 0);
        me_.feet = kGraveyard; // avatar vanishes for everyone (snap teleport)
        me_.vel = {};
        sh::DeathMsg m{network().peerId(), killer};
        network().send(sh::kChanDeath, sh::encode(m), true);
        applyDeath(m.victim, m.killer);
    }

    void applyDeath(uint8_t victim, uint8_t killer) {
        auto& kRow = scores_[killer];
        auto& vRow = scores_[victim];
        if (killer != victim) kRow.kills++;
        vRow.deaths++;
        toast(peerName(killer) + "  >>  " + peerName(victim), colorU32(killer));
        if (victim == network().peerId())      sfx_.play(sh::Sound::Death);
        else if (killer == network().peerId()) sfx_.play(sh::Sound::Kill);

        if (!roundOver_ && kRow.kills >= kKillTarget) {
            roundOver_ = true;
            winner_ = killer;
            roundEndAt_ = time_;
            sfx_.play(winner_ == network().peerId() ? sh::Sound::Win : sh::Sound::Lose);
        }
    }

    void respawn() {
        // Farthest spawn from any living enemy.
        std::vector<glm::vec3> enemies;
        scene().forEach<vke::NetworkComponent>([&](vke::Entity& e, vke::NetworkComponent& nc) {
            if (nc.remote && e.name == "player" && e.transform().position.y > -10.0f)
                enemies.push_back(e.transform().position - glm::vec3(0, 0.55f, 0));
        });
        const sh::SpawnPoint* best = &map_.spawns[0];
        float bestScore = -1.0f;
        for (const sh::SpawnPoint& sp : map_.spawns) {
            float nearest = 1e9f;
            for (const glm::vec3& e : enemies)
                nearest = std::min(nearest, glm::distance(sp.feet, e));
            if (nearest > bestScore) {
                bestScore = nearest;
                best = &sp;
            }
        }
        me_ = {};
        me_.feet = best->feet;
        yaw_ = best->yawDeg;
        pitch_ = 0.0f;
        hp_ = kMaxHp;
        dead_ = false;
        protectUntil_ = time_ + kProtectTime;
        sfx_.play(sh::Sound::Respawn);
    }

    void resetRound() {
        for (auto& [peer, row] : scores_) row = {};
        roundOver_ = false;
        feed_.clear();
        if (sessionActive_) respawn();
    }

    // ---- per-frame -------------------------------------------------------

    void onUpdate(float dt) override {
        time_ += dt;
        fireCooldown_ = std::max(0.0f, fireCooldown_ - dt);
        heavyCooldown_ = std::max(0.0f, heavyCooldown_ - dt);
        recoil_ *= std::exp(-14.0f * dt);
        muzzleFlash_ *= std::exp(-30.0f * dt);
        damageFlash_ = std::max(0.0f, damageFlash_ - 2.2f * dt);

        const bool inSession = network().inSession();

        const bool esc = window().keyDown(vke::Key::Escape);
        if (esc && !prevEsc_ && inSession) menuOpen_ = !menuOpen_;
        prevEsc_ = esc;

        const bool wantCapture = inSession && sessionActive_ && !menuOpen_;
        if (wantCapture != captured_) {
            window().setCursorCaptured(wantCapture);
            captured_ = wantCapture;
            mouseInit_ = false; // re-seed deltas so the view doesn't jump
        }

        auto* cam = scene().find(camId_);
        if (!cam) return;

        if (inSession && sessionActive_) {
            if (captured_) updateLook();

            const bool canAct = captured_ && !dead_ && !roundOver_;
            if (!dead_) {
                sh::MoveInput in;
                if (canAct && !ImGui::GetIO().WantCaptureKeyboard) {
                    const float yawRad = glm::radians(yaw_);
                    const glm::vec2 fwd{-std::sin(yawRad), -std::cos(yawRad)};
                    const glm::vec2 right{-fwd.y, fwd.x};
                    glm::vec2 wish{0.0f};
                    if (window().keyDown(vke::Key::W)) wish += fwd;
                    if (window().keyDown(vke::Key::S)) wish -= fwd;
                    if (window().keyDown(vke::Key::D)) wish += right;
                    if (window().keyDown(vke::Key::A)) wish -= right;
                    if (std::getenv("SHOOTER_AUTORUN")) { // dev hook: approach
                        float nearest = 1e9f;             // but keep 3.5u apart
                        scene().forEach<vke::NetworkComponent>(
                            [&](vke::Entity& e, vke::NetworkComponent& nc) {
                                if (nc.remote && e.name == "player")
                                    nearest = std::min(
                                        nearest, glm::distance(e.transform().position,
                                                               me_.feet));
                            });
                        if (nearest > 3.5f) wish += fwd;
                    }
                    if (glm::dot(wish, wish) > 0.0f) wish = glm::normalize(wish);
                    in.wishDir = wish;
                    in.sprint = window().keyDown(vke::Key::LeftShift);
                    in.jump = window().keyDown(vke::Key::Space);
                }
                const sh::MoveEvents ev = sh::stepPlayer(me_, in, map_.solids, dt);
                if (ev.jumped) sfx_.play(sh::Sound::Jump, 0.5f);
                if (ev.landed) sfx_.play(sh::Sound::Land,
                                         std::min(0.2f + ev.landSpeed * 0.06f, 0.9f));
                const float hSpeed = glm::length(glm::vec2(me_.vel.x, me_.vel.z));
                if (me_.grounded && hSpeed > 0.5f) bobPhase_ += dt * hSpeed * 1.7f;
            }

            if (auto* body = scene().find(bodyId_)) {
                body->transform().position = me_.feet + glm::vec3(0, 0.55f, 0);
                body->transform().rotation = {0.0f, yaw_, 0.0f};
            }

            if (canAct && !ImGui::GetIO().WantCaptureMouse) {
                // Dev hook (scripted smoke tests): fire both weapons on cooldown.
                const bool autofire = std::getenv("SHOOTER_AUTOFIRE") != nullptr;
                if (heavyCooldown_ <= 0.0f &&
                    (window().mouseButtonDown(vke::Mouse::Right) || autofire))
                    fire(*cam, true);
                else if (fireCooldown_ <= 0.0f &&
                         (window().mouseButtonDown(vke::Mouse::Left) || autofire))
                    fire(*cam, false);
            }

            if (dead_ && !roundOver_ && time_ >= respawnAt_) respawn();
            if (roundOver_ && time_ >= roundEndAt_ + kBannerTime) resetRound();

            stepBolts(dt);
            scanRemoteBolts(*cam);
            characters_.update(scene(), dt, time_, roundOver_, winner_, kPlayerColors);

            // Dev hook: aim the camera at the nearest remote player so
            // scripted smoke tests can screenshot the character rendering.
            if (std::getenv("SHOOTER_LOOKAT")) {
                float best = 1e9f;
                glm::vec3 target{0.0f};
                scene().forEach<vke::NetworkComponent>(
                    [&](vke::Entity& e, vke::NetworkComponent& nc) {
                        if (!nc.remote || e.name != "player") return;
                        const float d = glm::distance(e.transform().position,
                                                      me_.feet);
                        if (d < best) {
                            best = d;
                            target = e.transform().position;
                        }
                    });
                if (best < 1e8f) {
                    const glm::vec3 eyePos = me_.feet + glm::vec3(0, sh::kEyeHeight, 0);
                    const glm::vec3 to = target - eyePos;
                    yaw_ = glm::degrees(std::atan2(-to.x, -to.z));
                    const float flat = glm::length(glm::vec2(to.x, to.z));
                    pitch_ = glm::degrees(std::atan2(to.y, flat));
                }
            }

            // Camera rides the player (or freezes where they died).
            glm::vec3 eye = dead_ ? deathEye_
                                  : me_.feet + glm::vec3(0, sh::kEyeHeight, 0);
            if (!dead_ && me_.grounded) eye.y += std::sin(bobPhase_) * 0.025f;
            cam->transform().position = eye;
            cam->transform().rotation = {pitch_, yaw_, 0.0f};
        }

        updateGun(*cam, inSession && sessionActive_ && !dead_);
    }

    void updateLook() {
        double mx, my;
        window().cursorPos(mx, my);
        if (!mouseInit_) {
            lastMx_ = mx;
            lastMy_ = my;
            mouseInit_ = true;
        }
        yaw_ -= float(mx - lastMx_) * kMouseSens;
        pitch_ -= float(my - lastMy_) * kMouseSens;
        pitch_ = glm::clamp(pitch_, -89.0f, 89.0f);
        lastMx_ = mx;
        lastMy_ = my;
    }

    void updateGun(vke::Entity& cam, bool visible) {
        auto* gun = scene().find(gunId_);
        auto* flash = scene().find(muzzleLightId_);
        if (!gun || !flash) return;
        if (!visible) {
            gun->transform().position = kGraveyard;
            flash->transform().position = kGraveyard;
            if (auto* l = flash->get<vke::LightComponent>()) l->intensity = 0.0f;
            return;
        }
        const auto& t = cam.transform();
        const glm::vec3 fwd = t.forward(), right = t.right(), up = t.up();
        const glm::vec3 barrel = t.position + fwd * (0.52f - recoil_ * 0.12f) +
                                 right * 0.22f - up * 0.18f;
        gun->transform().position = barrel;
        gun->transform().rotation = t.rotation;
        flash->transform().position = barrel + fwd * 0.45f;
        if (auto* l = flash->get<vke::LightComponent>())
            l->intensity = muzzleFlash_ * 3.5f;
        // The viewmodel itself catches the flash: a hot emissive pulse that
        // decays with muzzleFlash_ (push-constant only — free per frame).
        if (auto* mr = gun->get<vke::MeshRendererComponent>()) {
            mr->material.emissive = {1.0f, 0.62f, 0.30f};
            mr->material.emissiveIntensity = muzzleFlash_ * 0.9f;
        }
    }

    // ---- bolts -----------------------------------------------------------

    struct Bolt {
        uint32_t entity = 0;
        bool active = false;
        bool heavy = false;
        glm::vec3 dir{0.0f};
        float dieAt = 0.0f;
    };

    void fire(vke::Entity& cam, bool heavy) {
        using namespace vke;
        const auto& t = cam.transform();
        const glm::vec3 dir = t.forward();
        const glm::vec3 origin =
            t.position + dir * 0.62f + t.right() * 0.20f - t.up() * 0.12f;

        Bolt* slot = nullptr;
        int poolCount = 0;
        for (Bolt& b : bolts_) {
            if (b.heavy != heavy) continue;
            ++poolCount;
            if (!slot && !b.active) slot = &b;
        }
        if (!slot && poolCount < (heavy ? kHeavyPool : kBoltPool)) {
            // First use: create the pooled entity (the only mid-game spawn;
            // the pool then lives for the whole session). Replicas capture
            // mesh/material at spawn, so heavy bolts need their own entities.
            auto& e = scene().createEntity(heavy ? "hbolt" : "bolt");
            e.transform().position = origin;
            // Projectile models (generated lathe OBJs, nose at -Z, authored at
            // world size — see assets/models/bolt.obj / shell.obj).
            auto& mr = e.add<MeshRendererComponent>();
            mr.mesh = renderer().loadModel(heavy ? "shooter/models/shell.obj"
                                                 : "shooter/models/bolt.obj");
            const glm::vec4 c = kPlayerColors[network().peerId() % 8];
            mr.material.albedo = heavy
                ? c * 1.1f + glm::vec4(0.75f, 0.65f, 0.45f, 0.0f) // hot, whiter core
                : c * 1.4f + glm::vec4(0.5f, 0.5f, 0.5f, 0.0f);
            mr.material.albedo.a = 1.0f;
            mr.material.shininess = 8.0f;
            mr.material.specular = 0.0f;
            // Energy bolts glow: emissive is lighting-independent, so tracers
            // read in shadow too (and it replicates with the spawn).
            mr.material.emissive = glm::vec3(c) * (heavy ? 0.8f : 0.65f) +
                                   glm::vec3(heavy ? 0.45f : 0.25f);
            mr.material.emissiveIntensity = heavy ? 2.2f : 1.7f;
            mr.castsShadows = false;
            mr.receivesShadows = false;
            auto& nc = e.add<NetworkComponent>();
            nc.lerpRate = 25.0f;
            bolts_.push_back({e.id(), false, heavy, dir, 0.0f});
            slot = &bolts_.back();
        }
        if (!slot) { // pool exhausted: steal the oldest flying bolt of this kind
            for (Bolt& b : bolts_)
                if (b.heavy == heavy && (!slot || b.dieAt < slot->dieAt)) slot = &b;
            if (!slot) return;
        }

        auto* e = scene().find(slot->entity);
        if (!e) return;
        e->transform().position = origin; // >8u from the graveyard: snaps remotely
        e->transform().rotation = {glm::degrees(std::asin(glm::clamp(dir.y, -1.0f, 1.0f))),
                                   glm::degrees(std::atan2(-dir.x, -dir.z)), 0.0f};
        slot->active = true;
        slot->dir = dir;
        slot->dieAt = time_ + (heavy ? kHeavyLife : kBoltLife);

        if (heavy) {
            heavyCooldown_ = kHeavyInterval;
            fireCooldown_ = std::max(fireCooldown_, 0.30f); // brief blaster lockout
            recoil_ = 2.2f;
            muzzleFlash_ = 1.6f;
            sfx_.play(sh::Sound::ShootHeavy, 1.0f);
        } else {
            fireCooldown_ = kFireInterval;
            recoil_ = 1.0f;
            muzzleFlash_ = 1.0f;
            sfx_.play(sh::Sound::Shoot, 0.9f);
        }
    }

    void stepBolts(float dt) {
        for (Bolt& b : bolts_) {
            if (!b.active) continue;
            auto* e = scene().find(b.entity);
            if (!e) { b.active = false; continue; }
            const float speed  = b.heavy ? kHeavySpeed : kBoltSpeed;
            const float radius = b.heavy ? 0.24f : 0.12f;
            const uint8_t damage = b.heavy ? kHeavyDamage : kBoltDamage;
            glm::vec3& pos = e->transform().position;
            pos += b.dir * speed * dt;
            if (b.heavy) // roll the shell so the tail fins read in flight
                e->transform().rotation.z += 420.0f * dt;

            bool done = time_ >= b.dieAt || pos.y < -40.0f;

            if (!done) {
                for (const sh::AABB& s : map_.solids)
                    if (sh::containsPoint(s, pos, radius)) { done = true; break; }
            }
            if (!done) {
                // Against the replicas as *we* see them: favor the shooter.
                scene().forEach<vke::NetworkComponent>(
                    [&](vke::Entity& pe, vke::NetworkComponent& nc) {
                        if (done || !nc.remote || pe.name != "player") return;
                        const glm::vec3 feet =
                            pe.transform().position - glm::vec3(0, 0.55f, 0);
                        if (!sh::containsPoint(sh::playerAabb(feet), pos, radius + 0.03f))
                            return;
                        sh::HitMsg m{nc.owner, network().peerId(), damage};
                        network().send(sh::kChanHit, sh::encode(m), true, nc.owner);
                        hitmarkUntil_ = time_ + 0.18f;
                        sfx_.play(sh::Sound::HitConfirm, 0.8f);
                        done = true;
                    });
            }
            if (done) {
                pos = kGraveyard; // park; snaps out of sight on remote peers
                b.active = false;
            }
        }
    }

    // Remote bolts announce themselves by appearing (or teleporting out of
    // the graveyard when their owner reuses the pooled entity) — play a
    // positional zap and make their smoothing snappier than the default.
    void scanRemoteBolts(vke::Entity& cam) {
        scene().forEach<vke::NetworkComponent>([&](vke::Entity& e, vke::NetworkComponent& nc) {
            const bool heavy = e.name == "hbolt";
            if (!nc.remote || (e.name != "bolt" && !heavy)) return;
            nc.lerpRate = 25.0f;
            const glm::vec3 pos = e.transform().position;
            auto it = remoteBoltPrev_.find(e.id());
            const bool fresh = it == remoteBoltPrev_.end();
            if ((fresh || glm::distance(it->second, pos) > 8.0f) && pos.y > -20.0f) {
                const glm::vec3 rel = pos - cam.transform().position;
                const float d = glm::length(rel);
                const float pan = d > 0.01f
                    ? glm::dot(rel / d, cam.transform().right()) * 0.5f + 0.5f
                    : 0.5f;
                sfx_.play(heavy ? sh::Sound::EnemyShootHeavy : sh::Sound::EnemyShoot,
                          (heavy ? 1.0f : 0.9f) / (1.0f + d * 0.09f), pan);
            }
            remoteBoltPrev_[e.id()] = pos;
        });
    }

    // ---- UI ---------------------------------------------------------------

    void toast(const std::string& text, ImU32 color) {
        feed_.push_back({text, color, time_ + 4.5f});
        if (feed_.size() > 6) feed_.pop_front();
    }

    void onGui() override {
        if (!network().inSession()) {
            drawMainMenu();
            return;
        }
        drawHud();
        if (window().keyDown(vke::Key::Tab) || roundOver_) drawScoreboard();
        if (menuOpen_) drawPauseMenu();
    }

    void drawMainMenu() {
        vke::Network& net = network();
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({vp->GetCenter().x, vp->GetCenter().y},
                                ImGuiCond_Always, {0.5f, 0.5f});
        ImGui::Begin("VKE Skirmish", nullptr,
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);

        ImGui::TextColored({1.0f, 0.65f, 0.25f, 1.0f}, "VKE  SKIRMISH");
        ImGui::TextDisabled("first to %d kills — up to 8 players", kKillTarget);
        ImGui::Separator();

        switch (net.state()) {
            case vke::NetState::Idle:
            case vke::NetState::Failed: {
                if (net.state() == vke::NetState::Failed) {
                    ImGui::TextColored({0.95f, 0.5f, 0.4f, 1.0f}, "Join failed: %s",
                                       net.failReason().c_str());
                    ImGui::Separator();
                }
                if (ImGui::Button("Host Game", {260.0f, 0.0f}))
                    if (net.host()) spawnAvatar();

                ImGui::SetNextItemWidth(170.0f);
                ImGui::InputTextWithHint("##join", "PIN or host:port", &joinText_);
                ImGui::SameLine();
                if (ImGui::Button("Join", {82.0f, 0.0f})) net.join(joinText_);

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
                if (ImGui::Button("Cancel", {260.0f, 0.0f})) net.disconnect();
                break;
            }
            default: break;
        }

        ImGui::Separator();
        ImGui::TextDisabled("WASD move    Space jump   Shift sprint");
        ImGui::TextDisabled("LMB blaster  RMB heavy    Tab scores  Esc menu");
        ImGui::Separator();
        bool fs = isFullscreen();
        if (ImGui::Checkbox("Fullscreen", &fs)) setFullscreen(fs);
        if (ImGui::Button("Quit", {260.0f, 0.0f})) close();
        ImGui::End();
    }

    // Colored name + chevron floating above every visible remote player.
    // Reproduces the renderer's camera math (inverse transform view, GL-style
    // perspective with the Vulkan Y flip) to project world points to screen.
    void drawNameplates(ImDrawList* dl, const ImVec2& sz) {
        auto* cam = scene().find(camId_);
        if (!cam || sz.x <= 0.0f || sz.y <= 0.0f) return;
        auto* cc = cam->get<vke::CameraComponent>();
        const glm::mat4 view = glm::inverse(cam->transform().matrix());
        glm::mat4 proj = glm::perspective(glm::radians(cc ? cc->fov : 75.0f),
                                          sz.x / sz.y, 0.1f, 200.0f);
        proj[1][1] *= -1.0f;
        const glm::mat4 vp = proj * view;
        const glm::vec3 eye = cam->transform().position;
        ImFont* font = ImGui::GetFont();
        const float fs = ImGui::GetFontSize();

        scene().forEach<vke::NetworkComponent>([&](vke::Entity& e,
                                                   vke::NetworkComponent& nc) {
            if (!nc.remote || e.name != "player") return;
            const glm::vec3 body = e.transform().position;
            if (body.y < -10.0f) return; // dead (parked in the graveyard)
            const glm::vec3 anchor = body + glm::vec3(0, 1.35f, 0); // above the head
            const float dist = glm::distance(eye, anchor);
            if (dist > 45.0f) return;
            if (sh::segmentBlocked(eye, anchor, map_.solids)) return; // occluded
            const glm::vec4 clip = vp * glm::vec4(anchor, 1.0f);
            if (clip.w <= 0.05f) return; // behind the camera
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            if (std::abs(ndc.x) > 1.1f || std::abs(ndc.y) > 1.1f) return;
            const ImVec2 p{(ndc.x * 0.5f + 0.5f) * sz.x,
                           (ndc.y * 0.5f + 0.5f) * sz.y};
            const float size = fs * glm::clamp(16.0f / dist, 0.85f, 1.5f);
            const float alpha = glm::clamp(1.6f - dist / 30.0f, 0.35f, 1.0f);
            const std::string name = peerName(nc.owner);
            const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, name.c_str());
            const ImVec2 tp{p.x - ts.x * 0.5f, p.y - ts.y - 8.0f};
            dl->AddText(font, size, {tp.x + 1.0f, tp.y + 1.0f},
                        IM_COL32(0, 0, 0, int(170 * alpha)), name.c_str());
            dl->AddText(font, size, tp, colorU32(nc.owner, alpha), name.c_str());
            dl->AddTriangleFilled({p.x - 5.0f, p.y - 6.0f}, {p.x + 5.0f, p.y - 6.0f},
                                  {p.x, p.y}, colorU32(nc.owner, alpha));
        });
    }

    void drawHud() {
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const ImVec2 sz = ImGui::GetIO().DisplaySize;
        const ImVec2 c{sz.x * 0.5f, sz.y * 0.5f};
        ImFont* font = ImGui::GetFont();
        const float fs = ImGui::GetFontSize();
        const uint8_t myId = network().peerId();

        drawNameplates(dl, sz);

        // Damage flash.
        if (damageFlash_ > 0.0f)
            dl->AddRectFilled({0, 0}, sz,
                              IM_COL32(210, 30, 25, int(damageFlash_ * 80)));

        if (!dead_) {
            // Crosshair (expands with recoil) + hitmarker.
            const float gap = 6.0f + recoil_ * 9.0f, len = 8.0f;
            const ImU32 white = IM_COL32(235, 235, 235, 210);
            dl->AddLine({c.x - gap - len, c.y}, {c.x - gap, c.y}, white, 2.0f);
            dl->AddLine({c.x + gap, c.y}, {c.x + gap + len, c.y}, white, 2.0f);
            dl->AddLine({c.x, c.y - gap - len}, {c.x, c.y - gap}, white, 2.0f);
            dl->AddLine({c.x, c.y + gap}, {c.x, c.y + gap + len}, white, 2.0f);
            dl->AddCircleFilled(c, 1.5f, white);
            if (time_ < hitmarkUntil_) {
                const ImU32 red = IM_COL32(255, 80, 60, 240);
                for (float sx : {-1.0f, 1.0f})
                    for (float sy : {-1.0f, 1.0f})
                        dl->AddLine({c.x + sx * 5, c.y + sy * 5},
                                    {c.x + sx * 13, c.y + sy * 13}, red, 2.5f);
            }
            // Heavy shot recharge, just under the crosshair (only while
            // recharging — a full bar would be noise).
            if (heavyCooldown_ > 0.0f) {
                const float frac = 1.0f - heavyCooldown_ / kHeavyInterval;
                const ImVec2 b0{c.x - 22.0f, c.y + 24.0f}, b1{c.x + 22.0f, c.y + 28.0f};
                dl->AddRectFilled(b0, b1, IM_COL32(15, 18, 24, 150), 2.0f);
                dl->AddRectFilled(b0, {b0.x + 44.0f * frac, b1.y},
                                  IM_COL32(255, 165, 60, 200), 2.0f);
            }
        }

        // Health bar, bottom left.
        {
            const ImVec2 p0{24.0f, sz.y - 56.0f}, p1{24.0f + 260.0f, sz.y - 30.0f};
            const float frac = float(hp_) / kMaxHp;
            dl->AddRectFilled(p0, p1, IM_COL32(15, 18, 24, 170), 4.0f);
            const ImU32 col = hp_ > 55   ? IM_COL32(90, 210, 110, 220)
                              : hp_ > 25 ? IM_COL32(235, 190, 60, 220)
                                         : IM_COL32(230, 70, 50, 220);
            dl->AddRectFilled(p0, {p0.x + 260.0f * std::max(frac, 0.0f), p1.y}, col, 4.0f);
            dl->AddRect(p0, p1, IM_COL32(200, 200, 200, 120), 4.0f);
            char buf[32];
            std::snprintf(buf, sizeof buf, "HP %d", hp_);
            dl->AddText(font, fs * 1.2f, {p0.x + 8, p0.y - fs * 1.5f},
                        IM_COL32(230, 230, 230, 230), buf);
            if (time_ < protectUntil_ && !dead_)
                dl->AddText(font, fs, {p1.x + 12, p0.y + 4},
                            IM_COL32(120, 200, 255, 220), "SHIELD");
        }

        // Score line, top right.
        {
            int myK = 0, leader = 0;
            if (auto it = scores_.find(myId); it != scores_.end()) myK = it->second.kills;
            for (const auto& [peer, row] : scores_) leader = std::max(leader, row.kills);
            char buf[80];
            std::snprintf(buf, sizeof buf, "KILLS %d   LEADER %d / %d", myK, leader,
                          kKillTarget);
            const ImVec2 ts = font->CalcTextSizeA(fs * 1.3f, FLT_MAX, 0, buf);
            dl->AddText(font, fs * 1.3f, {sz.x - ts.x - 24.0f, 20.0f},
                        IM_COL32(235, 235, 235, 220), buf);
        }

        // Hosting PIN, top left — visible so friends can join mid-match.
        float feedY = 20.0f;
        if (network().isHost()) {
            const std::string pin = "PIN  " + network().pin();
            dl->AddText(font, fs * 1.3f, {24.0f, feedY},
                        IM_COL32(120, 230, 140, 230), pin.c_str());
            feedY += fs * 1.8f;
        }

        // Kill feed under the PIN.
        while (!feed_.empty() && feed_.front().until < time_) feed_.pop_front();
        for (const FeedItem& f : feed_) {
            dl->AddText(font, fs * 1.1f, {24.0f, feedY}, f.color, f.text.c_str());
            feedY += fs * 1.4f;
        }

        // Death / respawn overlay.
        if (dead_ && !roundOver_) {
            dl->AddRectFilled({0, 0}, sz, IM_COL32(30, 5, 5, 110));
            char buf[48];
            std::snprintf(buf, sizeof buf, "RESPAWN IN %.1f",
                          std::max(0.0f, respawnAt_ - time_));
            const ImVec2 ts = font->CalcTextSizeA(fs * 2.2f, FLT_MAX, 0, buf);
            dl->AddText(font, fs * 2.2f, {c.x - ts.x * 0.5f, c.y - fs * 3.0f},
                        IM_COL32(240, 210, 200, 240), buf);
        }

        // Round winner banner.
        if (roundOver_) {
            const std::string headline = winner_ == myId
                ? "YOU WIN THE ROUND"
                : peerName(winner_) + " WINS THE ROUND";
            const ImVec2 ts = font->CalcTextSizeA(fs * 2.6f, FLT_MAX, 0, headline.c_str());
            dl->AddText(font, fs * 2.6f, {c.x - ts.x * 0.5f, sz.y * 0.24f},
                        colorU32(winner_), headline.c_str());
            char buf[48];
            std::snprintf(buf, sizeof buf, "next round in %.0f",
                          std::max(0.0f, roundEndAt_ + kBannerTime - time_));
            const ImVec2 ts2 = font->CalcTextSizeA(fs * 1.3f, FLT_MAX, 0, buf);
            dl->AddText(font, fs * 1.3f, {c.x - ts2.x * 0.5f, sz.y * 0.24f + ts.y + 8},
                        IM_COL32(220, 220, 220, 220), buf);
        }
    }

    void drawScoreboard() {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({vp->GetCenter().x, vp->Size.y * 0.30f},
                                ImGuiCond_Always, {0.5f, 0.0f});
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGui::Begin("Scoreboard", nullptr,
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoFocusOnAppearing);

        // Everyone we know of: score rows + connected peers + ourselves.
        std::vector<uint8_t> ids;
        for (const auto& [peer, row] : scores_) ids.push_back(peer);
        for (uint8_t p : network().peers())
            if (std::find(ids.begin(), ids.end(), p) == ids.end()) ids.push_back(p);
        if (std::find(ids.begin(), ids.end(), network().peerId()) == ids.end())
            ids.push_back(network().peerId());
        std::sort(ids.begin(), ids.end(), [this](uint8_t a, uint8_t b) {
            const Row ra = scores_.count(a) ? scores_.at(a) : Row{};
            const Row rb = scores_.count(b) ? scores_.at(b) : Row{};
            return ra.kills != rb.kills ? ra.kills > rb.kills : a < b;
        });

        if (ImGui::BeginTable("scores", 4)) {
            ImGui::TableSetupColumn("player", ImGuiTableColumnFlags_WidthFixed, 170.0f);
            ImGui::TableSetupColumn("K", ImGuiTableColumnFlags_WidthFixed, 46.0f);
            ImGui::TableSetupColumn("D", ImGuiTableColumnFlags_WidthFixed, 46.0f);
            ImGui::TableSetupColumn("ping", ImGuiTableColumnFlags_WidthFixed, 70.0f);
            ImGui::TableHeadersRow();
            for (uint8_t id : ids) {
                const Row row = scores_.count(id) ? scores_.at(id) : Row{};
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const glm::vec4& col = kPlayerColors[id % 8];
                std::string name = peerName(id);
                if (id == network().peerId()) name += "  (you)";
                else if (id == 0)             name += "  (host)";
                ImGui::TextColored({col.r, col.g, col.b, 1.0f}, "%s", name.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%d", row.kills);
                ImGui::TableNextColumn();
                ImGui::Text("%d", row.deaths);
                ImGui::TableNextColumn();
                if (id == network().peerId()) ImGui::TextDisabled("-");
                else if (network().isHost() || id == 0)
                    ImGui::Text("%.0f", double(network().rttMs(id)));
                else ImGui::TextDisabled("-");
            }
            ImGui::EndTable();
        }
        ImGui::End();
    }

    void drawPauseMenu() {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({vp->GetCenter().x, vp->GetCenter().y},
                                ImGuiCond_Always, {0.5f, 0.5f});
        ImGui::Begin("Paused", nullptr,
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);

        if (network().isHost()) {
            ImGui::Text("PIN:");
            ImGui::SameLine();
            ImGui::TextColored({0.4f, 0.9f, 0.5f, 1.0f}, "%s", network().pin().c_str());
            ImGui::Separator();
        }
        if (ImGui::Button("Resume", {240, 0})) menuOpen_ = false;
        bool fs = isFullscreen();
        if (ImGui::Checkbox("Fullscreen", &fs)) setFullscreen(fs);
        ImGui::Separator();
        if (ImGui::Button("Leave Match", {240, 0})) {
            network().disconnect();
            endSession(); // in case onDisconnected doesn't fire for self-leave
        }
        if (ImGui::Button("Quit", {240, 0})) close();
        ImGui::End();
    }

    // ---- state -------------------------------------------------------------

    sh::MapData map_;
    sh::Characters characters_;

    uint32_t camId_ = 0, bodyId_ = 0;
    uint32_t gunId_ = 0, muzzleLightId_ = 0;

    sh::PlayerState me_;
    float yaw_ = 0.0f, pitch_ = 0.0f;
    double lastMx_ = 0.0, lastMy_ = 0.0;
    bool mouseInit_ = false;
    bool captured_ = false;
    float bobPhase_ = 0.0f;

    int hp_ = kMaxHp;
    bool dead_ = false;
    float respawnAt_ = 0.0f, protectUntil_ = 0.0f;
    glm::vec3 deathEye_{0.0f};

    std::vector<Bolt> bolts_;
    std::unordered_map<uint32_t, glm::vec3> remoteBoltPrev_;
    float fireCooldown_ = 0.0f, heavyCooldown_ = 0.0f;
    float recoil_ = 0.0f, muzzleFlash_ = 0.0f;

    struct Row {
        int kills = 0, deaths = 0;
    };
    std::map<uint8_t, Row> scores_;
    bool roundOver_ = false;
    uint8_t winner_ = 0;
    float roundEndAt_ = 0.0f;

    struct FeedItem {
        std::string text;
        ImU32 color = 0;
        float until = 0.0f;
    };
    std::deque<FeedItem> feed_;
    float hitmarkUntil_ = 0.0f, damageFlash_ = 0.0f;

    bool sessionActive_ = false;
    bool menuOpen_ = false, prevEsc_ = false;
    std::string joinText_;

    sh::Sfx sfx_;
    float time_ = 0.0f;
};

int main() {
    vke::AppConfig cfg;
    cfg.title = "VKE Skirmish";
    cfg.width = 1600;
    cfg.height = 900;
    cfg.editor = false;
    cfg.gui = true; // ImGui menus/HUD without the editor panels
    cfg.mode = vke::RenderMode::Continuous;

    ShooterGame game(cfg);
    game.run();
    return 0;
}
