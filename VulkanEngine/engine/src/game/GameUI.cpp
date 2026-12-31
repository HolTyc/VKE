#include "vke/GameUI.hpp"

#include "../render/CameraView.hpp"
#include "vke/Texture.hpp"

#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>

namespace vke {
namespace {

// UI authored in logical pixels at 1280 x 720. Retain the aspect ratio on
// smaller screens and inside a docked editor viewport.
float scaleFor(glm::vec2 viewport) {
    return std::max(.001f, std::min(viewport.x / 1280, viewport.y / 720));
}

// Compute the camera matrix only if a widget needs it, once per layout pass.
struct Layout {
    Scene& scene;
    glm::vec2 viewport;
    uint32_t cameraOverride;
    float scale = scaleFor(viewport);
    std::optional<glm::mat4> viewProjection;

    std::optional<glm::vec2> project(glm::vec3 world) {
        if (viewport.x <= 0 || viewport.y <= 0) return {};
        if (!viewProjection) {
            const auto* camera = sceneCamera(scene, cameraOverride);
            if (!camera) return {};
            const float aspect = viewport.x / viewport.y;
            if (scene.is2D) viewProjection = spriteCamera(camera).GetViewProjection(aspect);
            else viewProjection = perspectiveProjection(*camera->get<CameraComponent>(), aspect)
                                * glm::inverse(camera->worldPose());
        }
        if (scene.is2D) world.z = 0;
        const auto clip = *viewProjection * glm::vec4(world, 1);
        if (!(clip.w > 0 && clip.z >= 0 && clip.z <= clip.w &&
              std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w)) return {};
        return (glm::vec2(clip) / clip.w + 1.f) * .5f * viewport;
    }

    std::optional<glm::vec2> topLeft(const UIComponent& ui) {
        if (!ui.follow) return ui.topLeft(viewport / scale) * scale;
        auto* target = scene.findByUuid(ui.follow);
        if (!target || !target->active()) return {};
        const auto at = project(glm::vec3(target->worldMatrix(scene.is2D)[3]));
        if (!at) return {};
        return *at + (ui.offset - ui.size * ui.anchor) * scale;
    }
};

struct Widget {
    UIComponent* ui;
    glm::vec2 topLeft;
};

void sortByOrder(std::vector<Widget>& elements) {
    std::stable_sort(elements.begin(), elements.end(),
                     [](const Widget& a, const Widget& b) { return a.ui->order < b.ui->order; });
}

ImU32 tint(glm::vec4 c) {
    return ImGui::ColorConvertFloat4ToU32({c.r, c.g, c.b, c.a});
}

} // namespace

std::optional<glm::vec2> worldToScreen(Scene& scene, glm::vec3 position, glm::vec2 viewport, uint32_t cameraOverride) {
    return Layout{scene, viewport, cameraOverride}.project(position);
}

void loadGameFont(const std::string& file) {
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    if (!std::filesystem::exists(file)) return;
    // Latin with all European accents, Greek, Cyrillic and punctuation.
    static constexpr ImWchar glyphs[] = {0x20, 0x024F, 0x0370, 0x052F, 0x1E00, 0x1EFF, 0x2000, 0x206F, 0x20A0, 0x20BF, 0};
    io.Fonts->AddFontFromFileTTF(file.c_str(), 36, nullptr, glyphs);
    ImGui_ImplVulkan_CreateFontsTexture();
}

void updateButtons(Scene& scene, glm::vec2 viewport, const UIInput& input, uint32_t cameraOverride) {
    Layout layout{scene, viewport, cameraOverride};
    std::vector<Widget> buttons;
    scene.forAll<UIComponent>([&](Entity& e, UIComponent& ui) {
        ui.clicked = ui.hovered = false;
        if (ui.kind == "button" && ui.visible && ui.enabled && e.active()) {
            if (auto pos = layout.topLeft(ui)) return buttons.push_back({&ui, *pos});
        }
        ui.focused = ui.automaticFocus = ui.focusRequested = false;
    });
    if (buttons.empty()) return;
    sortByOrder(buttons);
    const int count = int(buttons.size());
    // Until the player or a script chooses, follow the first available
    // button. A newly enabled Start can then take priority over Leave.
    int focus = -1, requested = -1, hover = -1;
    for (int i = 0; i < count; ++i) {
        auto& button = *buttons[i].ui;
        if (button.focused && !button.automaticFocus) focus = i;
        if (button.focusRequested && requested < 0) requested = i;
        button.focused = button.automaticFocus = button.focusRequested = false;
        const auto local = (input.cursor - buttons[i].topLeft) / layout.scale;
        if (input.cursor.x >= 0 && input.cursor.y >= 0 && local.x >= 0 && local.y >= 0 &&
            local.x < button.size.x && local.y < button.size.y)
            hover = i; // the topmost button wins in an overlap
    }
    if (requested >= 0) focus = requested;
    const bool automatic = focus < 0 && !input.next && !input.previous && !(hover >= 0 && input.click);
    focus = (std::max(focus, 0) + count + int(input.next) - int(input.previous)) % count;
    if (hover >= 0) {
        buttons[hover].ui->hovered = true;
        if (input.click) focus = hover;
    }
    buttons[focus].ui->focused = true;
    buttons[focus].ui->automaticFocus = automatic;
    buttons[focus].ui->clicked = input.accept || (hover >= 0 && input.click);
}

void drawGameUI(Scene& scene, glm::vec2 origin, glm::vec2 viewport, uint32_t cameraOverride) {
    Layout layout{scene, viewport, cameraOverride};
    std::vector<Widget> elements;
    scene.forEach<UIComponent>([&](Entity&, UIComponent& ui) {
        if (ui.visible && ui.size.x > 0 && ui.size.y > 0)
            if (auto pos = layout.topLeft(ui)) elements.push_back({&ui, *pos});
    });
    if (elements.empty()) return;
    sortByOrder(elements);
    auto* list = ImGui::GetBackgroundDrawList();
    list->PushClipRect({origin.x, origin.y}, {origin.x + viewport.x, origin.y + viewport.y}, true);
    auto* font = ImGui::GetFont();
    for (auto* other : ImGui::GetIO().Fonts->Fonts)
        if (other->FontSize > font->FontSize) font = other;

    const float scale = layout.scale;
    for (auto [ui, pos] : elements) {
        const auto topLeft = origin + pos;
        const auto size = ui->size * scale;
        const ImVec2 a{topLeft.x, topLeft.y}, b{a.x + size.x, a.y + size.y};
        const auto color = tint(ui->color);
        if (ui->kind == "image") {
            if (const auto* image = ui->texture.get()) {
                const float x = .5f / image->width(), y = .5f / image->height(); // see renderSprites
                list->AddImage((ImTextureID)image->descriptorSet(), a, b, {x, y}, {1 - x, 1 - y}, color);
            }
            else list->AddRectFilled(a, b, color); // a solid color panel
        } else if (ui->kind == "panel") {
            list->AddRectFilled(a, b, tint(ui->background));
        } else if (ui->kind == "bar") {
            list->AddRectFilled(a, b, tint(ui->background));
            const float width = size.x * std::clamp(ui->value, 0.f, 1.f);
            if (width > 0) list->AddRectFilled(a, {a.x + width, b.y}, color);
        } else if (ui->kind == "button" || ui->kind == "text") {
            const bool button = ui->kind == "button";
            if (button) {
                const float radius = std::min(8 * scale, size.y * .2f);
                const auto bg = ui->hovered ? glm::mix(ui->background, ui->color, .12f) : ui->background;
                list->AddRectFilled(a, b, tint(bg), radius);
                if (ui->enabled && ui->focused) list->AddRect(a, b, color, radius, 0, std::max(1.f, 2 * scale));
            } else if (ui->background.a > 0) list->AddRectFilled(a, b, tint(ui->background));
            if (ui->text.empty()) continue;
            const auto ink = ui->color * glm::vec4(1, 1, 1, button && !ui->enabled ? .5f : 1.f);
            const float nominal = std::max(1.f, scale * ui->fontSize);
            const auto natural = font->CalcTextSizeA(nominal, FLT_MAX, 0, ui->text.c_str());
            const float fit = std::min({1.f, (button ? .9f : 1.f) * size.x / std::max(1.f, natural.x),
                                       size.y / std::max(1.f, natural.y)});
            const ImVec2 p{a.x + (size.x - natural.x * fit) * .5f, a.y + (size.y - natural.y * fit) * .5f};
            const auto effect = [&](glm::vec2 offset, glm::vec4 color) {
                color.a *= ink.a;
                list->AddText(font, nominal * fit, {p.x + offset.x, p.y + offset.y}, tint(color), ui->text.c_str());
            };
            if (ui->shadow.a > 0) effect(glm::round(ui->shadowOffset * scale), ui->shadow);
            if (ui->outline.a > 0 && ui->outlineWidth > 0) {
                const float radius = std::max(1.f, std::round(ui->outlineWidth * scale));
                const float diagonal = std::round(radius * .7071f);
                for (float sign : {-1.f, 1.f}) {
                    effect({sign * radius, 0}, ui->outline);
                    effect({0, sign * radius}, ui->outline);
                    effect({sign * diagonal, diagonal}, ui->outline);
                    effect({sign * diagonal, -diagonal}, ui->outline);
                }
            }
            list->AddText(font, nominal * fit, p, tint(ink), ui->text.c_str());
        }
    }
    list->PopClipRect();
}

} // namespace vke
