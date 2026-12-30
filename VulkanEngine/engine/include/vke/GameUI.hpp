#pragma once

#include <glm/vec2.hpp>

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

void updateButtons(Scene& scene, glm::vec2 viewport, const UIInput& input);
void drawGameUI(Scene& scene, glm::vec2 origin, glm::vec2 viewport);

} // namespace vke
