#pragma once

// Third-person player characters: 9 KayKit low-poly heroes (CC0, see
// assets/models/kaykit/LICENSE-*.txt), rendered with the engine's skinned
// pipeline. The networked "player" entity is an invisible anchor (it carries
// the hitbox position everyone shoots at); every peer dresses the anchors it
// sees with a LOCAL puppet entity — a SkinnedMeshRendererComponent driven by
// a small movement state machine (idle / run / strafes / backpedal / air,
// Cheer for the round winner). Puppets are pooled and parked, never
// destroyed mid-match, exactly like the bolt pool.

#include <vke/vke.hpp>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sh {

class Characters {
public:
    // Everything the arsenal glbs bundle that a blaster arena doesn't need.
    static bool keepNode(const std::string& name) {
        static const char* drop[] = {"Sword", "Shield", "Axe",   "Crossbow", "Dagger",
                                     "Staff", "Wand",   "Arrow", "Quiver",   "Bow",
                                     "Blade", "Mug",    "Smokebomb", "Spellbook"};
        for (const char* d : drop)
            if (name.find(d) != std::string::npos) return false;
        return true;
    }

    void load(vke::Renderer3D& renderer, float targetHeight) {
        gunMesh_ = renderer.loadModel("shooter/models/kenney/blaster-n.glb");
        static const char* files[] = {
            "shooter/models/kaykit/Knight.glb",
            "shooter/models/kaykit/Barbarian.glb",
            "shooter/models/kaykit/Mage.glb",
            "shooter/models/kaykit/Rogue.glb",
            "shooter/models/kaykit/Rogue_Hooded.glb",
            "shooter/models/kaykit/Skeleton_Warrior.glb",
            "shooter/models/kaykit/Skeleton_Mage.glb",
            "shooter/models/kaykit/Skeleton_Rogue.glb",
            "shooter/models/kaykit/Skeleton_Minion.glb",
        };
        for (const char* f : files) {
            PerModel pm;
            pm.model = renderer.loadSkinnedModel(f, &Characters::keepNode);
            const float height = pm.model->boundsMax().y; // feet sit at y=0
            pm.scale = height > 0.1f ? targetHeight / height : 1.0f;
            pm.clips[Idle]    = pm.model->clipIndex("Idle");
            pm.clips[Run]     = pm.model->clipIndex("Running_A");
            pm.clips[StrafeL] = pm.model->clipIndex("Running_Strafe_Left");
            pm.clips[StrafeR] = pm.model->clipIndex("Running_Strafe_Right");
            pm.clips[Back]    = pm.model->clipIndex("Walking_Backwards");
            pm.clips[Air]     = pm.model->clipIndex("Jump_Idle");
            pm.clips[Cheer]   = pm.model->clipIndex("Cheer");
            for (int& c : pm.clips)
                if (c < 0) c = pm.clips[Idle] >= 0 ? pm.clips[Idle] : 0;
            pm.handJoint = pm.model->jointIndex("handslot.r");
            models_.push_back(std::move(pm));
        }
    }

    // Dress every remote "player" anchor with a puppet and animate it from
    // how the anchor moves. Call once per frame while in a session.
    void update(vke::Scene& scene, float dt, float now, bool roundOver, uint8_t winner,
                const glm::vec4* palette) {
        if (models_.empty()) return;
        seen_.clear();

        // Snapshot the anchors first: creating puppet entities inside
        // scene.forEach would grow the entity vector mid-iteration.
        anchors_.clear();
        scene.forEach<vke::NetworkComponent>([&](vke::Entity& e, vke::NetworkComponent& nc) {
            if (!nc.remote || e.name != "player") return;
            anchors_.push_back({e.id(), nc.owner, e.transform().position,
                                e.transform().rotation.y});
        });

        if (std::getenv("SHOOTER_DEBUG") && ++debugTick_ % 120 == 0)
            std::fprintf(stderr, "[chars] anchors=%zu puppets=%zu\n", anchors_.size(),
                         puppets_.size());

        for (const Anchor& a : anchors_) {
            seen_.insert(a.entity);
            Puppet& p = ensure(scene, a.entity, a.owner, palette);
            auto* pe = scene.find(p.entity);
            if (!pe) continue;
            auto* smr = pe->get<vke::SkinnedMeshRendererComponent>();
            if (!smr) continue;
            const PerModel& pm = models_[a.owner % models_.size()];

            const glm::vec3 feet = a.pos - glm::vec3(0.0f, 0.55f, 0.0f);
            glm::vec3 v{0.0f};
            if (p.hasPrev && dt > 1e-5f) {
                v = (feet - p.prevPos) / dt;
                if (glm::length(feet - p.prevPos) > 8.0f) v = {}; // respawn/death snap
            }
            p.prevPos = feet;
            p.hasPrev = true;
            p.vel = glm::mix(p.vel, v, 1.0f - std::exp(-12.0f * dt));

            pe->transform().position = feet;
            // KayKit characters face +Z; the engine's forward is -Z.
            pe->transform().rotation = {0.0f, a.yaw + 180.0f, 0.0f};
            pe->transform().scale = glm::vec3(pm.scale);

            // ---- pick a clip -------------------------------------------
            const float hSpeed = glm::length(glm::vec2(p.vel.x, p.vel.z));
            State next;
            if (roundOver) {
                next = a.owner == winner ? Cheer : Idle;
            } else if (std::abs(p.vel.y) > 2.2f) {
                next = Air;
            } else if (hSpeed > 1.2f) {
                // Velocity in the anchor's own frame decides run vs strafe
                // vs backpedal (the anchor yaw is where the player looks).
                const float yawRad = glm::radians(a.yaw);
                const glm::vec2 fwd{-std::sin(yawRad), -std::cos(yawRad)};
                const glm::vec2 right{-fwd.y, fwd.x};
                const glm::vec2 dir = glm::vec2(p.vel.x, p.vel.z) / hSpeed;
                const float f = glm::dot(dir, fwd);
                const float s = glm::dot(dir, right);
                if (std::abs(f) >= std::abs(s))
                    next = f < 0.0f ? Back : Run;
                else
                    next = s > 0.0f ? StrafeR : StrafeL;
            } else {
                next = Idle;
            }

            // Small hold time stops flicker between neighbouring states.
            if (next != p.state && (now - p.lastSwitch > 0.15f || next == Air)) {
                p.state = next;
                p.lastSwitch = now;
                smr->play(pm.clips[p.state]);
            }
            const bool locomotion =
                p.state == Run || p.state == StrafeL || p.state == StrafeR || p.state == Back;
            smr->speed = locomotion ? glm::clamp(hSpeed / 6.5f, 0.75f, 1.7f) : 1.0f;

            // Blaster in the weapon-mount joint: entity transform decomposed
            // from puppet x jointGlobal (the engine's Euler order is YXZ).
            // Oversized like KayKit's own weapon props — chibi proportions —
            // and nudged muzzle-ward so the grip sits in the fist.
            if (pm.handJoint >= 0) {
                if (auto* ge = scene.find(p.gun)) {
                    const glm::mat4 M =
                        pe->transform().matrix() *
                        pm.model->jointGlobal(smr->clip, smr->time, pm.handJoint) *
                        glm::translate(glm::mat4{1.0f}, {0.0f, 0.04f, -0.12f}) *
                        glm::rotate(glm::mat4{1.0f}, glm::radians(-90.0f),
                                    glm::vec3{0.0f, 1.0f, 0.0f});
                    const float sc = glm::length(glm::vec3(M[0]));
                    const glm::mat4 R = glm::mat4(glm::mat3(M) * (1.0f / sc));
                    float ry = 0, rx = 0, rz = 0;
                    glm::extractEulerAngleYXZ(R, ry, rx, rz);
                    ge->transform().position = glm::vec3(M[3]);
                    ge->transform().rotation = {glm::degrees(rx), glm::degrees(ry),
                                                glm::degrees(rz)};
                    ge->transform().scale = glm::vec3(sc * 2.1f);
                }
            }
        }

        // Anchors that vanished (peer left): park their puppet for reuse.
        for (auto it = puppets_.begin(); it != puppets_.end();) {
            if (seen_.count(it->first)) {
                ++it;
                continue;
            }
            if (auto* pe = scene.find(it->second.entity)) {
                pe->transform().position = {-100.0f, -80.0f, -100.0f};
                free_.push_back(it->second.entity);
                if (auto* ge = scene.find(it->second.gun))
                    ge->transform().position = {-100.0f, -80.0f, -100.0f};
                freeGuns_.push_back(it->second.gun);
            }
            it = puppets_.erase(it);
        }
    }

    // Session teardown: caller has already waited for the GPU (endSession).
    void reset(vke::Scene& scene) {
        for (auto& [anchor, p] : puppets_) {
            if (scene.find(p.entity)) scene.destroyEntity(p.entity);
            if (scene.find(p.gun)) scene.destroyEntity(p.gun);
        }
        for (uint32_t id : free_)
            if (scene.find(id)) scene.destroyEntity(id);
        for (uint32_t id : freeGuns_)
            if (scene.find(id)) scene.destroyEntity(id);
        puppets_.clear();
        free_.clear();
        freeGuns_.clear();
    }

private:
    enum State { Idle = 0, Run, StrafeL, StrafeR, Back, Air, Cheer, StateCount };

    struct PerModel {
        std::shared_ptr<vke::SkinnedModel> model;
        float scale = 1.0f;
        int clips[StateCount] = {0};
        int handJoint = -1;
    };

    struct Puppet {
        uint32_t entity = 0;
        uint32_t gun = 0;
        glm::vec3 prevPos{0.0f};
        glm::vec3 vel{0.0f};
        bool hasPrev = false;
        State state = Idle;
        float lastSwitch = -1.0f;
    };

    struct Anchor {
        uint32_t entity;
        uint8_t owner;
        glm::vec3 pos;
        float yaw;
    };

    Puppet& ensure(vke::Scene& scene, uint32_t anchorId, uint8_t owner,
                   const glm::vec4* palette) {
        auto it = puppets_.find(anchorId);
        if (it != puppets_.end()) return it->second;

        Puppet p;
        if (!free_.empty()) {
            p.entity = free_.back();
            free_.pop_back();
            p.gun = freeGuns_.back();
            freeGuns_.pop_back();
        } else {
            p.entity = scene.createEntity("puppet").id();
            p.gun = scene.createEntity("pgun").id();
        }
        const PerModel& pm = models_[owner % models_.size()];
        if (auto* ge = scene.find(p.gun)) {
            auto& gm = ge->has<vke::MeshRendererComponent>()
                           ? *ge->get<vke::MeshRendererComponent>()
                           : ge->add<vke::MeshRendererComponent>();
            gm.mesh = gunMesh_;
            gm.material.albedo = glm::mix(glm::vec4(1.0f), palette[owner % 8], 0.22f);
            gm.material.albedo.a = 1.0f;
            gm.material.shininess = 48.0f;
            gm.material.specular = 0.35f;
        }
        if (auto* pe = scene.find(p.entity)) {
            auto& smr = pe->has<vke::SkinnedMeshRendererComponent>()
                            ? *pe->get<vke::SkinnedMeshRendererComponent>()
                            : pe->add<vke::SkinnedMeshRendererComponent>();
            smr.model = pm.model;
            smr.material.albedo = glm::mix(glm::vec4(1.0f), palette[owner % 8], 0.42f);
            smr.material.albedo.a = 1.0f;
            smr.material.shininess = 12.0f;
            smr.material.specular = 0.12f;
            smr.play(pm.clips[Idle], /*restart=*/true);
            smr.loop = true;
            smr.speed = 1.0f;
        }
        return puppets_.emplace(anchorId, p).first->second;
    }

    std::vector<PerModel> models_;
    std::unordered_map<uint32_t, Puppet> puppets_; // keyed by anchor entity id
    std::vector<uint32_t> free_;                   // parked puppet entities
    std::vector<uint32_t> freeGuns_;               // parked hand-gun entities
    std::shared_ptr<vke::Mesh> gunMesh_;
    std::unordered_set<uint32_t> seen_;
    std::vector<Anchor> anchors_;                  // per-frame scratch
    long debugTick_ = 0;
};

} // namespace sh
