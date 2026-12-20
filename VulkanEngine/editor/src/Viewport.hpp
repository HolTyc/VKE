#pragma once

#include <vke/Renderer3D.hpp>
#include <glm/glm.hpp>

class Viewport {
public:
    glm::vec2 pos{}, size{};
    bool grid = true, snap = false, handles = true;

    void reset(vke::Entity& camera, bool is2D);
    void frame(vke::Entity& camera, vke::Entity& entity, bool is2D);
    // Returns true for transform changes. Camera navigation is editor-only.
    bool draw(vke::Renderer3D& renderer, vke::Scene& scene, vke::Entity& camera,
              uint32_t& selection);
    void drawGrid(vke::Renderer3D& renderer, vke::Entity& camera, bool is2D);
    bool dragging() const { return dragAxis_ >= 0; }
    void cancelDrag() { dragAxis_ = -1; }

private:
    std::unique_ptr<vke::Pipeline> gridPipeline_;
    int dragAxis_ = -1; // 0..2 axis, 3 camera plane
    glm::vec2 dragStart_{}, axisScreen_{};
    glm::vec3 original_{};
    float unitsPerPixel_ = 0;
};
