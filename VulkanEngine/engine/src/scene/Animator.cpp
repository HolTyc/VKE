// Playback of SkinnedMeshRendererComponent: clocks, fades and states.
#include "vke/Components.hpp"
#include "vke/Scene.hpp"
#include "vke/SkinnedModel.hpp"

#include <algorithm>
#include <cmath>

namespace vke {

bool SkinnedMeshRendererComponent::play(const std::string& name, float seconds) {
    const int index = model ? model->clipIndex(name) : -1;
    if (index < 0) return false;
    if (index != clip) fadeTo(index, seconds);
    current.clear();
    return true;
}

bool SkinnedMeshRendererComponent::setState(const std::string& name) {
    const auto it = states.find(name);
    if (it == states.end()) return false;
    if (name == current || !model) return true;
    fadeTo(model->clipIndex(it->second.clip), it->second.fade);
    current = name;
    return true;
}

void SkinnedMeshRendererComponent::advance(float dt) {
    if (!model) return;
    if (state != entered) {
        const bool first = current.empty();
        entered = state;
        if (setState(state) && first) { // nothing to blend from yet
            fading.clear();
            weight = 1;
        }
    }
    if (!playing) return;

    auto fadeIn = [dt](float& weight, float seconds) {
        weight = seconds > 0 ? std::min(weight + dt / seconds, 1.f) : 1.f;
    };
    auto move = [&](int index, float& clock, float rate, bool repeat) { // false at the end
        clock += dt * rate;
        const float length = model->clipDuration(index);
        if (length <= 0) return true;
        if (!repeat) {
            clock = std::clamp(clock, 0.f, length);
            return rate < 0 ? clock > 0 : clock < length;
        }
        clock = std::fmod(clock, length);
        if (clock < 0) clock += length; // negative playback speed
        return true;
    };
    for (Layer& layer : fading) {
        fadeIn(layer.weight, layer.fade);
        move(layer.clip, layer.time, layer.speed, layer.loop);
    }
    fadeIn(weight, fade);
    if (weight >= 1) fading.clear();

    const auto it = states.find(current);
    const AnimationState* now = it == states.end() ? nullptr : &it->second;
    if (!move(clip, time, speed * (now ? now->speed : 1), now ? now->loop : loop) && now && !now->next.empty())
        setState(now->next);
}

bool SkinnedMeshRendererComponent::setBoneRotation(const std::string& name, glm::vec3 degrees) {
    if (!model || name.empty() || model->jointIndex(name) < 0) return false;
    if (degrees == glm::vec3(0)) bones.erase(name);
    else bones[name].rotation = degrees;
    return true;
}

SkeletonPose SkinnedMeshRendererComponent::pose() const {
    auto out = fading.empty() ? model->pose(clip, time) : model->pose(fading.front().clip, fading.front().time);
    if (!fading.empty()) {
        for (size_t i = 1; i < fading.size(); ++i)
            out.blend(model->pose(fading[i].clip, fading[i].time), fading[i].weight);
        out.blend(model->pose(clip, time), weight);
    }
    for (const auto& [name, offset] : bones) {
        const int index = model->jointIndex(name);
        if (index < 0 || name.empty()) continue;
        Transform turn;
        turn.rotation = offset.rotation;
        out.r[index] *= glm::quat_cast(turn.rotationMatrix());
    }
    return out;
}

glm::mat4 SkinnedMeshRendererComponent::joint(const std::string& name) const {
    return model ? model->jointGlobal(pose(), model->jointIndex(name)) : glm::mat4(1);
}

void updateAttachments(Scene& scene) {
    // Several things in the hands of one character need its pose only once.
    const SkinnedMeshRendererComponent* posed = nullptr;
    SkeletonPose pose;
    scene.forEach<BoneAttachmentComponent>([&](Entity& e, BoneAttachmentComponent& attachment) {
        attachment.pose = glm::mat4(1);
        const auto* rig = e.parent() ? e.parent()->get<SkinnedMeshRendererComponent>() : nullptr;
        const int bone = rig && rig->model ? rig->model->jointIndex(attachment.bone) : -1;
        if (bone < 0) return;
        if (rig != posed) pose = rig->pose(), posed = rig;
        const glm::mat4 joint = rig->model->jointGlobal(pose, bone);
        const glm::vec3 x(joint[0]), y(joint[1]);
        if (glm::length(x) < 1e-6f || glm::length(glm::cross(x, y)) < 1e-9f) return; // scaled to nothing
        const glm::vec3 right = glm::normalize(x), up = glm::normalize(y - right * glm::dot(right, y));
        attachment.pose = glm::mat4(glm::mat3(right, up, glm::cross(right, up)));
        attachment.pose[3] = joint[3];
    });
}

} // namespace vke
