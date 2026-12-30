#pragma once

#include "SpriteBatch.h"
#include "vke/Scene.hpp"

#include <glm/gtc/matrix_transform.hpp>

namespace vke {

// Keep world labels and the scene on the same camera, including the editor view.
inline Entity* sceneCamera(Scene& scene, uint32_t overrideId) {
    if (auto* camera = overrideId ? scene.find(overrideId) : nullptr)
        if (camera->has<CameraComponent>()) return camera;
    return scene.primaryCamera();
}

inline Camera2D spriteCamera(const Entity* camera) {
    Camera2D view;
    if (camera) {
        view.Position = glm::vec2(camera->worldMatrix(true)[3]);
        view.OrthoSize = std::max(.01f, camera->get<CameraComponent>()->orthoSize);
    }
    return view;
}

inline glm::mat4 perspectiveProjection(const CameraComponent& lens, float aspect) {
    auto projection = glm::perspective(glm::radians(lens.fov), aspect, lens.nearClip, lens.farClip);
    projection[1][1] *= -1.f; // Vulkan clip space is Y-down.
    return projection;
}

} // namespace vke
