#pragma once

#include <glm/vec2.hpp>

namespace vke {

class Scene;

// Coordinates are window pixels, relative to the upper left of the viewport.
// The runtime maps these controls from keyboard, gamepad and mouse bindings.
struct UIInput {
    bool next = false, previous = false, accept = false, click = false;
    glm::vec2 cursor{-1};
};

void updateButtons(Scene& scene, glm::vec2 viewport, const UIInput& input);
void drawGameUI(Scene& scene, glm::vec2 origin, glm::vec2 viewport);

} // namespace vke
