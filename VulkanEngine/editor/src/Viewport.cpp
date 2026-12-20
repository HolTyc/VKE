#include "Viewport.hpp"
#include "ViewportMath.hpp"
#include "EditorStyle.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <limits>

using namespace glm;
using namespace vke;

namespace {
ImVec2 screen(vec2 v) {
    return {v.x, v.y};
}

mat4 projectionView(Entity& camera, bool is2D, float aspect) {
    const auto& cam = *camera.get<CameraComponent>();
    float h = cam.orthoSize;
    mat4 p = is2D ? ortho(-h * aspect, h * aspect, -h, h, -1.f, 1.f)
                  : perspective(radians(cam.fov), aspect, cam.nearClip, cam.farClip);
    p[1][1] *= -1;
    return p * inverse(camera.transform().matrix());
}

Mesh* mesh(Entity& e) {
    auto* mr = e.get<MeshRendererComponent>();
    return mr ? mr->mesh.get() : nullptr;
}

uint32_t pick(Scene& scene, const mat4& pv, vec2 ndc) {
    const mat4 inv = inverse(pv);
    vec4 start = inv * vec4(ndc, 0, 1), end = inv * vec4(ndc, 1, 1);
    vec3 origin = vec3(start) / start.w, direction = vec3(end) / end.w - origin;
    uint32_t hit = 0;
    int layer = std::numeric_limits<int>::min();
    float limit = 1;
    for (auto& e : scene.entities()) {
        auto& t = e->transform();
        if (scene.is2D) {
            const auto* sprite = e->get<SpriteComponent>();
            if (sprite && sprite->layer >= layer && view::hitSprite(vec2(origin), t)) {
                hit = e->id();
                layer = sprite->layer;
            }
        } else if (auto* m = mesh(*e)) {
            if (any(equal(t.scale, vec3{0}))) continue;
            mat4 local = inverse(t.matrix());
            vec3 o = local * vec4(origin, 1), d = local * vec4(direction, 0);
            float distance = m->source == "primitive:sphere"
                                 ? view::intersectSphere(o, d, limit)
                                 : view::intersectBox(o, d, m->boundsMin(), m->boundsMax(), limit);
            if (distance < limit) {
                hit = e->id();
                limit = distance;
            }
        }
    }
    return hit;
}

void compass(ImDrawList* dl, vec2 center, const Transform& cam) {
    mat3 rotation = transpose(mat3(cam.rotationMatrix()));
    for (int i = 0; i < 3; ++i) {
        vec2 end = center + vec2(rotation[i]) * vec2{29, -29};
        if (length(end - center) < 9) continue;
        dl->AddLine(screen(center), screen(end), ui::axes[i], 1.8f);
        dl->AddCircleFilled(screen(end), 9, ui::axes[i], 20);
        dl->AddText(screen(end - vec2{4.5f, 8.5f}), ui::base, i == 0 ? "X" : i == 1 ? "Y" : "Z");
    }
    dl->AddCircleFilled(screen(center), 3.5f, ui::ink);
}

void selectionBounds(ImDrawList* dl, Entity& e, bool is2D, const mat4& pv, vec2 pos, vec2 size) {
    auto* m = mesh(e);
    if (is2D ? !e.has<SpriteComponent>() : !m) return;
    vec3 lo = is2D ? vec3{-.5f, -.5f, 0} : m->boundsMin();
    vec3 hi = is2D ? vec3{.5f, .5f, 0} : m->boundsMax();
    mat4 model = e.transform().matrix();
    if (is2D) {
        Transform flat = e.transform();
        flat.rotation.x = flat.rotation.y = flat.position.z = 0;
        model = flat.matrix();
    }
    vec2 points[8];
    const int count = is2D ? 4 : 8;
    for (int i = 0; i < count; ++i) {
        vec4 p = pv * model * vec4(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1);
        if (p.w < .01f || p.z < 0) return;
        points[i] = pos + (.5f + vec2(p) / p.w * .5f) * size;
    }
    for (int i = 0; i < count; ++i) {
        for (int bit = 1; bit < count; bit *= 2) {
            if (i & bit) continue;
            dl->AddLine(screen(points[i]), screen(points[i | bit]),
                        is2D ? ui::mint : IM_COL32(234, 222, 255, 190), 1.6f);
        }
        if (is2D) dl->AddCircleFilled(screen(points[i]), 3.2f, ui::ink, 12);
    }
}
} // namespace

void Viewport::reset(Entity& camera, bool is2D) {
    camera.transform().position = is2D ? vec3(0) : vec3(4, 3.8f, 6.4f);
    camera.transform().rotation = is2D ? vec3(0) : vec3(-22, 32, 0);
    camera.get<CameraComponent>()->orthoSize = 4;
    cancelDrag();
}

void Viewport::frame(Entity& camera, Entity& entity, bool is2D) {
    auto& t = entity.transform();
    auto& cam = camera.transform();
    float aspect = size.y > 0 ? size.x / size.y : 1;
    if (is2D) {
        cam.position = vec3(vec2(t.position), 0);
        camera.get<CameraComponent>()->orthoSize =
            std::clamp(length(vec2(t.scale)) / std::min(aspect, 1.f), 1.5f, 1000.f);
    } else {
        vec3 center = t.position;
        float radius = 1;
        if (auto* m = mesh(entity)) {
            center = t.matrix() * vec4((m->boundsMin() + m->boundsMax()) * .5f, 1);
            radius = .5f * length((m->boundsMax() - m->boundsMin()) * t.scale);
        }
        cam.position = center - cam.forward() * std::max(1.f, 3.2f * radius / std::min(aspect, 1.f));
    }
    cancelDrag();
}

bool Viewport::draw(Renderer3D& renderer, Scene& scene, Entity& camera, uint32_t& selection) {
    const auto& io = ImGui::GetIO();
    const auto scale = io.DisplayFramebufferScale;
    renderer.setSceneViewport({{int(pos.x * scale.x), int(pos.y * scale.y)},
                               {uint32_t(size.x * scale.x), uint32_t(size.y * scale.y)}});
    const bool flat = scene.is2D;
    auto& cam = camera.transform();
    auto& lens = *camera.get<CameraComponent>();
    const vec2 mouse{io.MousePos.x, io.MousePos.y};
    const vec2 ndc = 2.f * (mouse - pos) / size - 1.f;
    const bool hovered = !io.WantCaptureMouse && all(lessThanEqual(abs(ndc), vec2{1})) &&
                         !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !ImGui::IsMousePosValid()) cancelDrag();

    if (hovered && !dragging()) {
        if (flat) {
            float old = lens.orthoSize;
            lens.orthoSize = std::clamp(old * std::pow(.9f, io.MouseWheel), .05f, 1000.f);
            vec2 shift = ndc * vec2(size.x / size.y, -1) * (old - lens.orthoSize);
            if (ImGui::IsMouseDown(ImGuiMouseButton_Right))
                shift -= vec2(io.MouseDelta.x, -io.MouseDelta.y) * (2 * lens.orthoSize / size.y);
            cam.position += vec3(shift, 0);
        } else
            cam.position += cam.forward() * io.MouseWheel * .6f;
    }

    auto* dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(screen(pos), screen(pos + size), true);
    if (flat)
        drawGrid(renderer, camera, true);
    else
        compass(dl, pos + vec2(size.x - 56, 56), cam);
    const mat4 pv = projectionView(camera, flat, size.x / size.y);
    bool clicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    auto* entity = scene.find(selection);
    if (entity) {
        selectionBounds(dl, *entity, flat, pv, pos, size);
        auto& t = entity->transform();
        vec4 clip = pv * vec4(flat ? vec3(vec2(t.position), 0) : t.position, 1);
        if (handles && clip.z >= 0 && clip.w > .01f && clip.z <= clip.w) {
            const vec2 center = pos + (.5f + vec2(clip) / clip.w * .5f) * size;
            const float units =
                2.f * (flat ? lens.orthoSize : clip.w * std::tan(radians(lens.fov) * .5f)) / size.y;
            const bool centerHit = hovered && length(mouse - center) < 10;
            for (int i = 0; i < (flat ? 2 : 3); ++i) {
                // Screen derivative for one world unit along this axis.
                vec2 axis = (vec2(pv[i]) - vec2(clip) / clip.w * pv[i].w) * (.5f * size / clip.w);
                if (length(axis) * units < .1f) continue;
                vec2 dir = normalize(axis), side{-dir.y, dir.x};
                float along = dot(mouse - center, dir);
                bool hit = hovered && !centerHit && along > 0 && along < 82 &&
                           std::abs(dot(mouse - center, side)) < 8;
                if (hit && clicked) {
                    dragAxis_ = i;
                    axisScreen_ = axis;
                    original_ = t.position;
                    dragStart_ = mouse;
                    clicked = false;
                }
                const auto color = hit || dragAxis_ == i ? ui::ink : ui::axes[i];
                auto end = center + dir * 67.f;
                dl->AddLine(screen(center), screen(end), IM_COL32(24, 22, 32, 180), 5);
                dl->AddLine(screen(center), screen(end), color, 3);
                dl->AddTriangleFilled(screen(end + dir * 12.f), screen(end + side * 6.f),
                                      screen(end - side * 6.f), color);
            }
            dl->AddCircleFilled(screen(center), 8, ui::base, 24);
            dl->AddCircle(screen(center), 7, centerHit ? ui::violet : ui::ink, 24, 2.4f);
            if (clicked && centerHit) {
                dragAxis_ = 3;
                original_ = t.position;
                dragStart_ = mouse;
                unitsPerPixel_ = units;
                clicked = false;
            }
        }
    }
    dl->PopClipRect();

    if (clicked) {
        selection = pick(scene, pv, ndc);
        entity = scene.find(selection);
        if (flat && entity && handles) {
            dragAxis_ = 3;
            original_ = entity->transform().position;
            dragStart_ = mouse;
            unitsPerPixel_ = 2 * lens.orthoSize / size.y;
        }
    }
    if (!dragging() || !entity || !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) return false;
    vec2 delta = mouse - dragStart_;
    vec3 next = original_;
    if (dragAxis_ == 3)
        next += (cam.right() * delta.x - cam.up() * delta.y) * unitsPerPixel_;
    else
        next[dragAxis_] += dot(delta, axisScreen_) / dot(axisScreen_, axisScreen_);
    if (snap || io.KeyCtrl) {
        for (int i = 0; i < (flat ? 2 : 3); ++i)
            if (dragAxis_ == 3 || i == dragAxis_) next[i] = std::round(next[i] * 2.f) * .5f;
    }
    if (next == entity->transform().position) return false;
    entity->transform().position = next;
    return true;
}

void Viewport::drawGrid(Renderer3D& renderer, Entity& camera, bool is2D) {
    if (!grid) return;
    if (!gridPipeline_) {
        gridPipeline_ = std::make_unique<Pipeline>(
            renderer.context(), renderer.swapchain().renderPass(), renderer.pipelineLayout(),
            assetPath("shaders/editor_grid.vert.spv"), assetPath("shaders/editor_grid.frag.spv"), false,
            PipelineOptions{.positionOnly = true, .transparent = true});
    }
    auto cmd = renderer.currentCommandBuffer();
    auto plane = renderer.primitive(Primitive::Plane);
    gridPipeline_->bind(cmd);
    const vec3 center = camera.transform().position;
    const float h = camera.get<CameraComponent>()->orthoSize;
    PushData push;
    push.model = projectionView(camera, is2D, size.x / size.y);
    push.albedo = is2D ? vec4(center.x, center.y, 2 * h * std::max(1.f, size.x / size.y),
                              view::gridStep(2 * h / size.y))
                       : vec4(center.x, center.z, 80, 1);
    push.params.x = is2D ? 1 : 0;
    vkCmdPushConstants(cmd, renderer.pipelineLayout(),
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    plane->bind(cmd);
    plane->draw(cmd);
}
