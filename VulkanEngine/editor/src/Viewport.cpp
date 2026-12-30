#include "Viewport.hpp"
#include "EditorStyle.hpp"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cstdio>
#include <limits>

using namespace glm;
using namespace vke;

namespace {
constexpr float handleLength = 67, ringRadius = 74;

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

struct Bounds {
    vec3 lo, hi;
};

// Local bounds of whatever an entity draws.
std::optional<Bounds> boundsOf(const Entity& e, bool is2D) {
    if (is2D) return e.has<SpriteComponent>() ? std::optional(Bounds{{-.5f, -.5f, 0}, {.5f, .5f, 0}}) : std::nullopt;
    if (auto* mr = e.get<MeshRendererComponent>(); mr && mr->mesh)
        return Bounds{mr->mesh->boundsMin(), mr->mesh->boundsMax()};
    if (auto* smr = e.get<SkinnedMeshRendererComponent>(); smr && smr->model)
        return Bounds{smr->model->boundsMin(), smr->model->boundsMax()};
    if (auto* portal = e.get<PortalComponent>())
        return Bounds{vec3(portal->size * -.5f, -.02f), vec3(portal->size * .5f, .02f)};
    return std::nullopt;
}

struct Hit {
    uint32_t id = 0;
    float distance = 1; // along the ray, 1 = far plane
};

Hit hitTest(Scene& scene, vec3 origin, vec3 direction) {
    Hit hit;
    int layer = std::numeric_limits<int>::min();
    for (auto& e : scene.entities()) {
        const auto bounds = boundsOf(*e, scene.is2D);
        if (!bounds) continue;
        const mat4 model = e->worldMatrix(scene.is2D);
        if (scene.is2D) {
            const int l = e->get<SpriteComponent>()->layer;
            if (l >= layer && view::hitSprite(vec2(origin), model)) {
                hit.id = e->id();
                layer = l;
            }
            continue;
        }
        if (determinant(model) == 0) continue;
        const mat4 local = inverse(model);
        const vec3 o = local * vec4(origin, 1), d = local * vec4(direction, 0);
        float distance = view::intersectBox(o, d, bounds->lo, bounds->hi, hit.distance);
        if (distance >= hit.distance) continue;
        if (auto* mr = e->get<MeshRendererComponent>(); mr && mr->mesh) {
            if (mr->mesh->source == "primitive:sphere")
                distance = view::intersectSphere(o, d, hit.distance);
            else if (!mr->mesh->triangles().empty())
                distance = view::intersectTriangles(o, d, mr->mesh->positions(), mr->mesh->triangles(),
                                                    hit.distance);
        }
        if (distance < hit.distance) hit = {e->id(), distance};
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

std::optional<vec2> onScreen(const mat4& transform, vec3 local, vec2 pos, vec2 size) {
    const vec4 p = transform * vec4(local, 1);
    if (p.w < .01f || p.z < 0) return std::nullopt;
    return pos + (.5f + vec2(p) / p.w * .5f) * size;
}

// Colliders do not have to match what is drawn, so show their own shape.
void colliderOutline(ImDrawList* dl, const Entity& e, bool is2D, const mat4& pv, vec2 pos, vec2 size) {
    const auto* c = e.get<ColliderComponent>();
    if (!c) return;
    const ImU32 color = c->trigger ? IM_COL32(248, 193, 110, 210) : IM_COL32(98, 222, 182, 210);
    const mat4 model = e.worldMatrix(is2D);
    auto line = [&](const mat4& transform, vec3 from, vec3 to) {
        const auto a = onScreen(transform, from, pos, size), b = onScreen(transform, to, pos, size);
        if (a && b) dl->AddLine(screen(*a), screen(*b), color, 1.5f);
    };
    if (c->shape == ColliderComponent::Shape::Sphere) {
        // Spheres stay round when the entity is stretched.
        const Transform pose = Transform::fromMatrix(model, {});
        const vec3 s = abs(pose.scale);
        const float radius = c->radius * std::max({s.x, s.y, is2D ? 0.f : s.z});
        const mat4 transform = pv * translate(mat4(1), vec3(model * vec4(c->offset, 1)));
        for (int axis = is2D ? 2 : 0; axis < 3; ++axis)
            for (int i = 0; i < 40; ++i) {
                vec3 points[2]{};
                for (int k = 0; k < 2; ++k) {
                    const float a = two_pi<float>() * (i + k) / 40;
                    points[k][(axis + 1) % 3] = std::cos(a) * radius;
                    points[k][(axis + 2) % 3] = std::sin(a) * radius;
                }
                line(transform, points[0], points[1]);
            }
        return;
    }
    const mat4 transform = pv * model;
    for (int i = 0; i < (is2D ? 4 : 8); ++i)
        for (int bit = 1; bit < (is2D ? 4 : 8); bit *= 2)
            if (!(i & bit)) {
                auto corner = [&](int n) {
                    return c->offset + c->size * vec3(n & 1 ? .5f : -.5f, n & 2 ? .5f : -.5f, is2D ? 0 : n & 4 ? .5f : -.5f);
                };
                line(transform, corner(i), corner(i | bit));
            }
}

void selectionBounds(ImDrawList* dl, Entity& e, bool is2D, bool active, const mat4& pv, vec2 pos, vec2 size) {
    colliderOutline(dl, e, is2D, pv, pos, size);
    const auto bounds = boundsOf(e, is2D);
    if (!bounds) return;
    const auto [lo, hi] = *bounds;
    const mat4 model = e.worldMatrix(is2D);
    vec2 points[8];
    const int count = is2D ? 4 : 8;
    for (int i = 0; i < count; ++i) {
        vec4 p = pv * model * vec4(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1);
        if (p.w < .01f || p.z < 0) return;
        points[i] = pos + (.5f + vec2(p) / p.w * .5f) * size;
    }
    const ImU32 color = !active ? IM_COL32(174, 157, 255, 150) : is2D ? ui::mint : IM_COL32(234, 222, 255, 190);
    for (int i = 0; i < count; ++i) {
        for (int bit = 1; bit < count; bit *= 2) {
            if (i & bit) continue;
            dl->AddLine(screen(points[i]), screen(points[i | bit]), color, 1.6f);
        }
        if (is2D) dl->AddCircleFilled(screen(points[i]), 3.2f, active ? ui::ink : color, 12);
    }
}
} // namespace

struct Viewport::View {
    mat4 pv, inversePv;
    vec2 pos, size, mouse;
    vec3 eye, forward; // of the camera
    vec3 right, up;
    float fov, orthoSize;
    bool flat;

    View(Entity& camera, bool is2D, vec2 pos, vec2 size, vec2 mouse)
        : pv(projectionView(camera, is2D, size.x / size.y)), inversePv(inverse(pv)), pos(pos), size(size),
          mouse(mouse), eye(camera.transform().position), forward(camera.transform().forward()),
          right(camera.transform().right()), up(camera.transform().up()),
          fov(camera.get<CameraComponent>()->fov), orthoSize(camera.get<CameraComponent>()->orthoSize),
          flat(is2D) {}

    std::optional<vec2> project(vec3 world) const {
        const vec4 clip = pv * vec4(world, 1);
        if (clip.w < .01f || clip.z < 0 || clip.z > clip.w) return std::nullopt;
        return pos + (.5f + vec2(clip) / clip.w * .5f) * size;
    }
    float unitsPerPixel(vec3 world) const {
        const float depth = (pv * vec4(world, 1)).w;
        return 2.f * (flat ? orthoSize : depth * std::tan(radians(fov) * .5f)) / size.y;
    }
    // From the near to the far plane, not normalized.
    void ray(vec2 at, vec3& origin, vec3& direction) const {
        const vec2 ndc = 2.f * (at - pos) / size - 1.f;
        const vec4 start = inversePv * vec4(ndc, 0, 1), end = inversePv * vec4(ndc, 1, 1);
        origin = vec3(start) / start.w;
        direction = vec3(end) / end.w - origin;
    }
    // Angle of the mouse around `axis`, or nothing for a ring seen edge-on.
    std::optional<float> angle(const TransformGroup& group, int axis) const {
        const vec3 normal = group.axes[axis];
        const vec3 toPivot = flat ? forward : normalize(group.pivot - eye);
        if (std::abs(dot(normal, toPivot)) < .2f) return std::nullopt;
        vec3 o, d;
        ray(mouse, o, d);
        const float slope = dot(normal, d);
        if (slope == 0) return std::nullopt;
        const vec3 p = o + d * (dot(normal, group.pivot - o) / slope) - group.pivot;
        return degrees(std::atan2(dot(p, group.axes[(axis + 2) % 3]), dot(p, group.axes[(axis + 1) % 3])));
    }
};

void Viewport::reset(Entity& camera, bool is2D) {
    camera.transform().position = is2D ? vec3(0) : vec3(4, 3.8f, 6.4f);
    camera.transform().rotation = is2D ? vec3(0) : vec3(-22, 32, 0);
    camera.get<CameraComponent>()->orthoSize = 4;
    cancelDrag();
}

void Viewport::frame(Entity& camera, Scene& scene, const Selection& selection) {
    if (selection.empty()) return;
    vec3 lo(std::numeric_limits<float>::max()), hi(-lo);
    for (uint32_t id : selection.ids()) {
        const Entity* e = scene.find(id);
        if (!e) continue;
        const mat4 model = e->worldMatrix(scene.is2D);
        // Something invisible still needs a sensible distance.
        const auto bounds = boundsOf(*e, scene.is2D).value_or(Bounds{vec3(-.5f), vec3(.5f)});
        for (int i = 0; i < 8; ++i) {
            const vec3 p = model * vec4(i & 1 ? bounds.hi.x : bounds.lo.x, i & 2 ? bounds.hi.y : bounds.lo.y,
                                        i & 4 ? bounds.hi.z : bounds.lo.z, 1);
            lo = min(lo, p);
            hi = max(hi, p);
        }
    }
    const vec3 center = (lo + hi) * .5f;
    const float narrow = size.y > 0 ? std::min(size.x / size.y, 1.f) : 1;
    auto& cam = camera.transform();
    if (scene.is2D) {
        cam.position = vec3(vec2(center), 0);
        camera.get<CameraComponent>()->orthoSize = std::clamp(length(vec2(hi - lo)) / narrow, 1.5f, 1000.f);
    } else
        cam.position = center - cam.forward() * std::max(1.f, 1.6f * length(hi - lo) / narrow);
    cancelDrag();
}

uint32_t Viewport::pick(Scene& scene, Entity& camera, vec2 at) const {
    vec3 o, d;
    View(camera, scene.is2D, pos, size, at).ray(at, o, d);
    return hitTest(scene, o, d).id;
}

void Viewport::pin(Entity& camera, bool flat, vec3 world, int number) const {
    if (size.x <= 0 || size.y <= 0) return;
    const auto clip = projectionView(camera, flat, size.x / size.y) * vec4(world, 1);
    if (clip.w <= 0 || (!flat && (clip.z < 0 || clip.z > clip.w))) return;
    const auto point = pos + (vec2(clip) / clip.w + 1.f) * .5f * size;
    if (any(lessThan(point, pos)) || any(greaterThan(point, pos + size))) return;
    auto* list = ImGui::GetBackgroundDrawList();
    char text[24];
    std::snprintf(text, sizeof(text), "%d", number);
    const auto label = ImGui::CalcTextSize(text);
    const vec2 badge = point + vec2(0, -21);
    list->PushClipRect(screen(pos), screen(pos + size), true);
    list->AddLine(screen(point), screen(badge), ui::gold, 2.f);
    list->AddCircleFilled(screen(badge), std::max(11.f, label.x * .5f + 4), ui::gold);
    list->AddText(screen(badge - vec2(label.x, label.y) * .5f), ui::base, text);
    list->PopClipRect();
}

vec3 Viewport::dropPoint(Scene& scene, Entity& camera, vec2 at) const {
    vec3 o, d;
    View(camera, scene.is2D, pos, size, at).ray(at, o, d);
    if (scene.is2D) return {o.x, o.y, 0};
    if (const Hit hit = hitTest(scene, o, d); hit.id) return o + d * hit.distance;
    if (const float t = -o.y / d.y; d.y < 0 && t > 0 && length(d * t) < 60) return o + d * t;
    return o + normalize(d) * 6.f;
}

// Draws the handles of the current tool and returns the one under the mouse.
Viewport::Handle Viewport::drawHandles(const View& view, bool interactive) {
    auto* dl = ImGui::GetBackgroundDrawList();
    const vec3 pivot = group_.pivot + offset_;
    const auto projected = view.project(pivot);
    if (tool == Tool::Select || !projected) return None;
    const vec2 center = *projected, mouse = view.mouse;
    const float units = view.unitsPerPixel(pivot);
    Handle hot = None;
    auto shade = [&](int i, bool hit) { return hit || handle_ == i ? ui::ink : ui::axes[i]; };

    if (tool == Tool::Rotate) {
        const vec3 toEye = view.flat ? -view.forward : normalize(view.eye - pivot);
        float nearest = 7;
        std::vector<ImVec2> front[3];
        for (int i = view.flat ? 2 : 0; i < 3; ++i) {
            const vec3 u = group_.axes[(i + 1) % 3], v = group_.axes[(i + 2) % 3];
            const bool facing = std::abs(dot(group_.axes[i], toEye)) > .98f;
            constexpr int steps = 72;
            std::optional<vec2> previous;
            bool previousFront = false;
            for (int s = 0; s <= steps; ++s) {
                const float a = two_pi<float>() * s / steps;
                const vec3 offset = (u * std::cos(a) + v * std::sin(a)) * ringRadius * units;
                const auto p = view.project(pivot + offset);
                // The half behind the object is only hinted at and cannot be grabbed.
                const bool isFront = facing || dot(offset, toEye) > -.02f * ringRadius * units;
                if (p && previous) {
                    if (isFront && previousFront) {
                        front[i].push_back(screen(*previous));
                        front[i].push_back(screen(*p));
                        const float distance = view::distanceToSegment(mouse, *previous, *p);
                        if (interactive && distance < nearest) {
                            nearest = distance;
                            hot = Handle(i);
                        }
                    } else
                        dl->AddLine(screen(*previous), screen(*p), (ui::axes[i] & 0xffffff) | 0x38000000, 1.5f);
                }
                previous = p;
                previousFront = isFront;
            }
        }
        for (int i = 0; i < 3; ++i)
            for (size_t s = 0; s + 1 < front[i].size(); s += 2)
                dl->AddLine(front[i][s], front[i][s + 1], shade(i, hot == i), 2.6f);
        dl->AddCircleFilled(screen(center), 3.5f, ui::ink, 12);
        return hot;
    }

    if (interactive && length(mouse - center) < 10) hot = Center;
    for (int i = 0; i < (view.flat ? 2 : 3); ++i) {
        // Screen derivative for one world unit along this axis.
        const auto tip = view.project(pivot + group_.axes[i] * units);
        if (!tip) continue;
        const vec2 axis = *tip - center; // about one pixel, less when foreshortened
        if (length(axis) < .1f) continue;
        const vec2 dir = normalize(axis), side{-dir.y, dir.x};
        const float along = dot(mouse - center, dir);
        const bool hit = interactive && hot != Center && along > 0 && along < 82 &&
                         std::abs(dot(mouse - center, side)) < 8;
        if (hit) hot = Handle(i);
        const auto color = shade(i, hit);
        const auto end = center + dir * handleLength;
        dl->AddLine(screen(center), screen(end), IM_COL32(24, 22, 32, 180), 5);
        dl->AddLine(screen(center), screen(end), color, 3);
        if (tool == Tool::Move)
            dl->AddTriangleFilled(screen(end + dir * 12.f), screen(end + side * 6.f), screen(end - side * 6.f), color);
        else
            dl->AddQuadFilled(screen(end - side * 5.5f), screen(end + dir * 11.f - side * 5.5f),
                              screen(end + dir * 11.f + side * 5.5f), screen(end + side * 5.5f), color);
    }
    const auto color = hot == Center || handle_ == Center ? ui::violet : ui::ink;
    if (tool == Tool::Move) {
        dl->AddCircleFilled(screen(center), 8, ui::base, 24);
        dl->AddCircle(screen(center), 7, color, 24, 2.4f);
    } else {
        dl->AddRectFilled(screen(center - 7.f), screen(center + 7.f), ui::base, 2);
        dl->AddRect(screen(center - 6.f), screen(center + 6.f), color, 2, 0, 2.4f);
    }
    return hot;
}

bool Viewport::drag(const View& view, Scene& scene) {
    const bool snapping = snap.on != ImGui::GetIO().KeyCtrl;
    const vec2 delta = view.mouse - dragStart_;
    char text[48];
    if (tool == Tool::Rotate) {
        if (const auto angle = view.angle(group_, handle_)) {
            // Follow the mouse around the ring any number of times.
            const float step = *angle - lastAngle_;
            turned_ += step - 360 * std::round(step / 360);
            lastAngle_ = *angle;
        } else {
            const auto& io = ImGui::GetIO();
            turned_ += degrees(dot(vec2(io.MouseDelta.x, io.MouseDelta.y), tangent_) / ringRadius);
        }
        const float angle = snapping ? view::snapped(turned_, snap.rotate) : turned_;
        std::snprintf(text, sizeof(text), "%.1f deg", angle);
        readout_ = text;
        return group_.rotate(scene, group_.axes[handle_], angle);
    }
    if (tool == Tool::Scale) {
        vec3 factor(1);
        const float along = handle_ == Center ? (delta.x - delta.y) / 100
                                              : dot(delta, normalize(axisScreen_)) / handleLength;
        const float value = std::max(snapping ? view::snapped(1 + along, snap.scale) : 1 + along, .01f);
        if (handle_ == Center)
            factor = {value, value, view.flat ? 1 : value};
        else
            factor[handle_] = value;
        std::snprintf(text, sizeof(text), "x %.2f", value);
        readout_ = text;
        return group_.scale(scene, factor);
    }
    vec3 move(0);
    if (handle_ == Center) {
        move = (view.right * delta.x - view.up * delta.y) * unitsPerPixel_;
        if (snapping)
            for (int i = 0; i < (view.flat ? 2 : 3); ++i)
                move[i] = view::snapped(group_.pivot[i] + move[i], snap.move) - group_.pivot[i];
    } else {
        // World axes snap to the grid itself, tilted ones in steps from the start.
        const vec3 axis = group_.axes[handle_];
        const float from = axis[handle_] == 1 ? group_.pivot[handle_] : 0;
        float along = dot(delta, axisScreen_) / dot(axisScreen_, axisScreen_);
        if (snapping) along = view::snapped(from + along, snap.move) - from;
        move = axis * along;
    }
    std::snprintf(text, sizeof(text), view.flat ? "%.2f, %.2f" : "%.2f, %.2f, %.2f", move.x, move.y, move.z);
    readout_ = text;
    offset_ = move;
    return group_.move(scene, move);
}

bool Viewport::draw(Renderer3D& renderer, Scene& scene, Entity& camera, Selection& selection) {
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
    if (dragging() && (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !ImGui::IsMousePosValid())) {
        // Pressing one of several selected sprites starts a drag. If it turns
        // out to be a click, it selects that sprite alone.
        if (!moved_ && clicked_) selection.set(clicked_);
        cancelDrag();
    }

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

    const View view(camera, flat, pos, size, mouse);
    auto* dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(screen(pos), screen(pos + size), true);
    if (flat)
        drawGrid(renderer, camera, true);
    else
        compass(dl, pos + vec2(size.x - 56, 56), cam);
    for (uint32_t id : selection.ids())
        if (auto* e = scene.find(id)) selectionBounds(dl, *e, flat, id == selection.active(), view.pv, pos, size);

    if (!dragging()) group_.begin(scene, selection, local || tool == Tool::Scale);
    const Handle hot = group_.empty() ? None : drawHandles(view, hovered && !dragging());
    if (dragging() && moved_ && !readout_.empty())
        if (const auto at = view.project(group_.pivot + offset_)) {
            const auto text = ImGui::CalcTextSize(readout_.c_str());
            const vec2 corner = *at + vec2(18, 20);
            dl->AddRectFilled(screen(corner), {corner.x + text.x + 14, corner.y + text.y + 8}, ui::panel, 5);
            dl->AddText({corner.x + 7, corner.y + 4}, ui::ink, readout_.c_str());
        }
    dl->PopClipRect();

    auto grab = [&](Handle handle, uint32_t clicked) {
        handle_ = handle;
        clicked_ = clicked;
        moved_ = false;
        dragStart_ = mouse;
        turned_ = 0;
        readout_.clear();
        unitsPerPixel_ = view.unitsPerPixel(group_.pivot);
        if (handle == Center) return;
        const vec2 center = *view.project(group_.pivot);
        const auto tip = view.project(group_.pivot + group_.axes[handle] * unitsPerPixel_);
        if (tip) axisScreen_ = (*tip - center) / unitsPerPixel_;
        if (tool != Tool::Rotate) return;
        lastAngle_ = view.angle(group_, handle).value_or(0);
        // The front of an edge-on ring moves along its projected plane.
        const vec3 toEye = flat ? -view.forward : normalize(view.eye - group_.pivot);
        const vec3 turn = cross(group_.axes[handle], toEye);
        const auto next = view.project(group_.pivot + turn * unitsPerPixel_ * ringRadius);
        tangent_ = next && length(*next - center) > 0 ? normalize(*next - center) : vec2(1, 0);
    };
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hot != None)
            grab(hot, 0);
        else {
            const uint32_t id = pick(scene, camera, mouse);
            if (io.KeyShift) {
                if (id) selection.toggle(id);
            } else {
                const bool several = selection.ids().size() > 1 && selection.contains(id);
                if (!several) selection.set(id);
                if (flat && id && tool == Tool::Move) {
                    group_.begin(scene, selection, local);
                    grab(Center, id);
                } else if (several)
                    selection.set(id);
            }
        }
    }
    if (!dragging()) return false;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        group_.restore(scene);
        cancelDrag();
        return false;
    }
    moved_ |= ImGui::IsMouseDragging(ImGuiMouseButton_Left);
    return moved_ && drag(view, scene);
}

void Viewport::drawGrid(Renderer3D& renderer, Entity& camera, bool is2D) {
    if (!grid) return;
    if (!gridPipeline_) {
        gridPipeline_ = std::make_unique<Pipeline>(
            renderer.context(), renderer.swapchain().renderPass(), renderer.pipelineLayout(),
            readSpirv(assetPath("shaders/editor_grid.vert.spv")), readSpirv(assetPath("shaders/editor_grid.frag.spv")),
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
