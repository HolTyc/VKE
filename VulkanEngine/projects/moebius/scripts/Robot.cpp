#include "Game.hpp"

#include <vke/Renderer3D.hpp>

#include <glm/gtc/quaternion.hpp>

#include <array>

using namespace game;

// Animates the robot. The engine plays one clip per skinned model without
// blending, and cannot hide a skinned model from the player's own eyes. So this
// samples the clips from the rig, blends them, points the head and arms where
// they should go, and moves one rigid mesh per joint: the child with its name.
class Robot : public vke::Script {
public:
    std::string rig = "assets/robot/rig.glb";

    void onStart() override {
        model = renderer().loadSkinnedModel(rig);
        parts.clear();
        for (auto* child : entity().children()) {
            const std::string joint = child->name == "belly" ? "body" : child->name == "mouth" ? "head" : child->name == "gun" ? "hand.R" : child->name;
            if (const int index = model->jointIndex(joint); index >= 0) parts.push_back({*child, index, child->name == "gun"});
        }
        for (const char* name : {"head", "eyes", "antenna", "tip"}) headJoints.push_back(model->jointIndex(name));
        head = model->jointIndex("head");
        for (int side = 0; side < 2; ++side) {
            arm[side] = model->jointIndex(side ? "arm.R" : "arm.L");
            hand[side] = model->jointIndex(side ? "hand.R" : "hand.L");
        }
        play("idle", 0);
    }

    void onUpdate(float dt) override {
        if (!model) return;
        choose(dt);
        time += dt * rate;
        previousTime += dt * previousRate;
        fade = std::min(fade + dt / fadeTime, 1.0f);
        Pose pose = sample(clip, time, looping);
        if (fade < 1) {
            const Pose from = sample(previous, previousTime, previousLooping);
            const float k = fade * fade * (3 - 2 * fade);
            for (int j = 0; j < model->jointCount(); ++j) {
                pose.at[j] = glm::mix(from.at[j], pose.at[j], k);
                pose.turn[j] = glm::slerp(from.turn[j], pose.turn[j], k);
                pose.size[j] = glm::mix(from.size[j], pose.size[j], k);
            }
        }

        // The feet go where the robot moves, the head looks where you look.
        const bool moving = state.speed > 0.4f && state.grounded;
        float lean = moving ? state.moveYaw : 0;
        backwards = moving && std::abs(lean) > 100;
        if (backwards) lean = wrap(lean + 180);
        twist += (glm::clamp(lean, -55.0f, 55.0f) - twist) * toward(dt, 10);
        transform().rotation = {0, state.look.y + twist, 0};
        transform().position = {0, -eyeHeight, 0};

        const float free = state.dancing ? 0.0f : 1.0f;
        lookWeight += (free - lookWeight) * toward(dt, 6);
        const float pitch = glm::clamp(state.look.x, -50.0f, 50.0f) * 0.7f * lookWeight;
        turnAbout(pose, headJoints, pose.at[head], rotation({pitch, -twist * lookWeight, 0}));

        const bool pointing = !state.dancing && (state.carrying || (state.hasGun && state.sinceShot < 1.6f));
        const float aimed[2] = {state.carrying && !state.dancing ? 1.0f : 0.0f, pointing ? 1.0f : 0.0f};
        for (int side = 0; side < 2; ++side) {
            aimWeight[side] += (aimed[side] - aimWeight[side]) * toward(dt, 14);
            if (aimWeight[side] < 0.01f) continue;
            const float up = state.carrying ? glm::clamp(state.look.x, -15.0f, 45.0f) - 8 : state.look.x;
            const glm::quat forward = glm::quat_cast(rotation({up + 90 + state.energy * 24, -twist, 0}));
            const glm::vec3 shoulder = pose.at[arm[side]], elbow = shoulder + forward * glm::vec3(side ? 0.02f : -0.02f, -0.15f, 0);
            pose.turn[arm[side]] = glm::slerp(pose.turn[arm[side]], forward, aimWeight[side]);
            pose.turn[hand[side]] = glm::slerp(pose.turn[hand[side]], forward, aimWeight[side]);
            pose.at[hand[side]] = glm::mix(pose.at[hand[side]], elbow, aimWeight[side]);
        }

        for (const Part& part : parts) {
            auto* e = part.entity.get(scene());
            if (!e) continue;
            auto& t = e->transform();
            if (part.gun) { // held above the hand, along the forearm
                t.position = pose.at[part.joint] + pose.turn[part.joint] * glm::vec3(0, -0.10f, -0.155f);
                t.rotation = vke::Transform::eulerFrom(glm::mat3_cast(pose.turn[part.joint]) * rotation({-90, 0, 0}), t.rotation);
                t.scale = glm::vec3(state.hasGun && !state.dancing ? 1.0f : 0.0f);
                continue;
            }
            t.position = pose.at[part.joint];
            t.rotation = vke::Transform::eulerFrom(glm::mat3_cast(pose.turn[part.joint]), t.rotation);
            t.scale = pose.size[part.joint];
            if (e->name == "tip" || e->name == "belly")
                if (auto* mesh = e->get<vke::MeshRendererComponent>()) mesh->material.albedo = glm::vec4(state.color, 1);
        }
    }

    VKE_SCRIPT(Robot, VKE_PROPERTY(rig))

private:
    struct Pose {
        std::array<glm::vec3, vke::MAX_JOINTS> at, size;
        std::array<glm::quat, vke::MAX_JOINTS> turn;
    };
    struct Part {
        vke::EntityRef entity;
        int joint;
        bool gun;
    };

    Pose sample(int index, float seconds, bool loop) const {
        const float length = std::max(model->clipDuration(index), 0.001f);
        if (loop) seconds -= length * std::floor(seconds / length);
        Pose pose;
        for (int j = 0; j < model->jointCount(); ++j) {
            const glm::mat4 m = model->jointGlobal(index, std::min(seconds, length), j);
            const glm::vec3 x(m[0]), y(m[1]), z(m[2]);
            pose.at[j] = m[3];
            pose.size[j] = {glm::length(x), glm::length(y), glm::length(z)};
            const glm::vec3 fx = x / pose.size[j].x, fy = glm::normalize(y - fx * glm::dot(fx, y));
            pose.turn[j] = glm::quat_cast(glm::mat3(fx, fy, glm::cross(fx, fy)));
        }
        return pose;
    }

    static void turnAbout(Pose& pose, const std::vector<int>& joints, glm::vec3 pivot, const glm::mat3& by) {
        const glm::quat q = glm::quat_cast(by);
        for (int j : joints) {
            pose.at[j] = pivot + q * (pose.at[j] - pivot);
            pose.turn[j] = q * pose.turn[j];
        }
    }

    void play(const char* name, float blend, bool loop = true, float speed = 1) {
        const int next = model->clipIndex(name);
        rate = speed;
        if (next < 0 || next == clip) return;
        previous = clip;
        previousTime = time;
        previousRate = rate;
        previousLooping = looping;
        clip = next;
        time = 0;
        looping = loop;
        fade = blend > 0 && previous >= 0 ? 0.0f : 1.0f;
        fadeTime = std::max(blend, 0.001f);
    }

    bool playing(const char* name) const { return clip == model->clipIndex(name) && time < model->clipDuration(clip); }

    void choose(float) {
        if (state.dancing) return play("dance", 0.25f);
        const float hard = std::exchange(state.landed, 0.0f);
        const bool jumped = std::exchange(state.jumped, false), dizzy = std::exchange(state.dizzy, false);
        if (jumped) return play("jump", 0.06f, false);
        if (!state.grounded) {
            airborne = true;
            if (!playing("jump")) play("fall", 0.18f);
            return;
        }
        if (std::exchange(airborne, false) && hard > 2.5f && state.speed < 3) return play("land", 0.04f, false);
        if (dizzy && state.speed < 1) return play("dizzy", 0.1f, false);
        if (state.speed > 0.4f) {
            const float direction = backwards ? -1.0f : 1.0f;
            if (state.speed > 2.6f) return play("run", 0.14f, true, direction * state.speed / 3.6f);
            return play("walk", 0.16f, true, direction * state.speed / 1.35f);
        }
        if (playing("land") || playing("dizzy")) return;
        play("idle", 0.22f);
    }

    std::shared_ptr<vke::SkinnedModel> model;
    std::vector<Part> parts;
    std::vector<int> headJoints;
    int head = -1, arm[2] = {-1, -1}, hand[2] = {-1, -1};
    int clip = -1, previous = -1;
    float time = 0, previousTime = 0, rate = 1, previousRate = 1, fade = 1, fadeTime = 0.1f;
    bool looping = true, previousLooping = true, airborne = false, backwards = false;
    float twist = 0, lookWeight = 1, aimWeight[2] = {};
};
