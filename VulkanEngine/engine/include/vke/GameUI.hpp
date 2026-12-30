#pragma once

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace vke {

class Scene;

// Coordinates are window pixels, relative to the upper left of the viewport.
// The runtime maps these controls from keyboard, gamepad and mouse bindings.
struct UIInput {
    bool next = false, previous = false, accept = false, click = false;
    glm::vec2 cursor{-1};
};

// The font of game text. Without the file, ImGui's own small one is used.
void loadGameFont(const std::string& file);

// Pixels from the viewport's top left. Empty without a camera or outside its frustum.
std::optional<glm::vec2> worldToScreen(Scene& scene, glm::vec3 position, glm::vec2 viewport, uint32_t cameraOverride = 0);
void updateButtons(Scene& scene, glm::vec2 viewport, const UIInput& input, uint32_t cameraOverride = 0);
void drawGameUI(Scene& scene, glm::vec2 origin, glm::vec2 viewport, uint32_t cameraOverride = 0);

} // namespace vke
