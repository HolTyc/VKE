#pragma once

#include "TransformTool.hpp"

#include <vke/Renderer3D.hpp>
#include <glm/glm.hpp>

#include <optional>
#include <string>

struct SnapSettings {
    bool on = false; // hold Ctrl to invert
    float move = .5f, rotate = 15, scale = .1f;
};

class Viewport {
public:
    glm::vec2 pos{}, size{};
    bool grid = true;
    Tool tool = Tool::Move;
    bool local = false; // handles follow the active entity instead of the world
    SnapSettings snap;

    void reset(vke::Entity& camera, bool is2D);
    void frame(vke::Entity& camera, vke::Scene& scene, const Selection& selection);
    // Returns true for transform changes. Camera navigation is editor-only.
    bool draw(vke::Renderer3D& renderer, vke::Scene& scene, vke::Entity& camera, Selection& selection);
    void drawGrid(vke::Renderer3D& renderer, vke::Entity& camera, bool is2D);
    bool dragging() const { return handle_ != None; }
    void cancelDrag() {
        handle_ = None;
        offset_ = {};
    }

    // The entity under a screen position, or 0.
    uint32_t pick(vke::Scene& scene, vke::Entity& camera, glm::vec2 screen) const;
    // Where something dropped at a screen position should go: on the surface
    // below it, else on the ground, else in front of the camera.
    glm::vec3 dropPoint(vke::Scene& scene, vke::Entity& camera, glm::vec2 screen) const;
    // Draws a numbered location marker when its note is visible.
    void pin(vke::Entity& camera, bool flat, glm::vec3 world, int number) const;

private:
    enum Handle { None = -1, X, Y, Z, Center };
    struct View; // projection helpers for one frame

    Handle drawHandles(const View& view, bool interactive);
    bool drag(const View& view, vke::Scene& scene);

    std::unique_ptr<vke::Pipeline> gridPipeline_, dataGridPipeline_;
    TransformGroup group_;
    Handle handle_ = None;
    bool moved_ = false;          // the drag has passed the click threshold
    uint32_t clicked_ = 0;        // selected alone if the drag stays a click
    glm::vec2 dragStart_{};
    glm::vec2 axisScreen_{};      // pixels per world unit along the dragged axis
    glm::vec2 tangent_{};         // screen direction of a turn, for rings seen edge-on
    glm::vec3 offset_{};          // how far the pivot was moved, to draw the handles there
    float unitsPerPixel_ = 0;
    float lastAngle_ = 0, turned_ = 0;
    std::string readout_;         // "45 deg" beside the pivot while dragging
};
