#include "vke/GameUI.hpp"

#include "vke/Scene.hpp"
#include "vke/Texture.hpp"

#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cfloat>
#include <filesystem>

namespace vke {
namespace {

// UI authored in logical pixels at 1280 x 720. Retain the aspect ratio on
// smaller screens and inside a docked editor viewport.
float scaleFor(glm::vec2 viewport) {
    return std::max(.001f, std::min(viewport.x / 1280, viewport.y / 720));
}

void sortByOrder(std::vector<UIComponent*>& elements) {
    std::stable_sort(elements.begin(), elements.end(),
                     [](auto* a, auto* b) { return a->order < b->order; });
}

ImU32 tint(glm::vec4 c) {
    return ImGui::ColorConvertFloat4ToU32({c.r, c.g, c.b, c.a});
}

} // namespace

void loadGameFont(const std::string& file) {
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    if (!std::filesystem::exists(file)) return;
    // Latin with all European accents, Greek, Cyrillic and punctuation.
    static constexpr ImWchar glyphs[] = {0x20, 0x024F, 0x0370, 0x052F, 0x1E00, 0x1EFF, 0x2000, 0x206F, 0x20A0, 0x20BF, 0};
    io.Fonts->AddFontFromFileTTF(file.c_str(), 36, nullptr, glyphs);
    ImGui_ImplVulkan_CreateFontsTexture();
}

void updateButtons(Scene& scene, glm::vec2 viewport, const UIInput& input) {
    std::vector<UIComponent*> buttons;
    scene.forEach<UIComponent>([&](Entity&, UIComponent& ui) {
        ui.clicked = ui.hovered = false;
        if (ui.kind == "button" && ui.visible && ui.enabled) buttons.push_back(&ui);
        else ui.focused = false;
    });
    if (buttons.empty()) return;
    sortByOrder(buttons);
    const int count = int(buttons.size());
    const float scale = scaleFor(viewport);
    int focus = 0, hover = -1;
    for (int i = 0; i < count; ++i) {
        auto& button = *buttons[i];
        if (button.focused) focus = i;
        button.focused = false;
        const auto local = input.cursor / scale - button.topLeft(viewport / scale);
        if (input.cursor.x >= 0 && input.cursor.y >= 0 && local.x >= 0 && local.y >= 0 &&
            local.x < button.size.x && local.y < button.size.y)
            hover = i; // the topmost button wins in an overlap
    }
    focus = (focus + count + int(input.next) - int(input.previous)) % count;
    if (hover >= 0) {
        buttons[hover]->hovered = true;
        if (input.click) focus = hover;
    }
    buttons[focus]->focused = true;
    buttons[focus]->clicked = input.accept || (hover >= 0 && input.click);
}

void drawGameUI(Scene& scene, glm::vec2 origin, glm::vec2 viewport) {
    std::vector<UIComponent*> elements;
    scene.forEach<UIComponent>([&](Entity&, UIComponent& ui) {
        if (ui.visible && ui.size.x > 0 && ui.size.y > 0) elements.push_back(&ui);
    });
    if (elements.empty()) return;
    sortByOrder(elements);
    auto* list = ImGui::GetBackgroundDrawList();
    list->PushClipRect({origin.x, origin.y}, {origin.x + viewport.x, origin.y + viewport.y}, true);
    auto* font = ImGui::GetFont();
    for (auto* other : ImGui::GetIO().Fonts->Fonts)
        if (other->FontSize > font->FontSize) font = other;

    const float scale = scaleFor(viewport);
    for (auto* ui : elements) {
        const auto topLeft = origin + ui->topLeft(viewport / scale) * scale;
        const auto size = ui->size * scale;
        const ImVec2 a{topLeft.x, topLeft.y}, b{a.x + size.x, a.y + size.y};
        const auto color = tint(ui->color);
        if (ui->kind == "image") {
            if (const auto* image = ui->texture.get()) {
                const float x = .5f / image->width(), y = .5f / image->height(); // see renderSprites
                list->AddImage((ImTextureID)image->descriptorSet(), a, b, {x, y}, {1 - x, 1 - y}, color);
            }
            else list->AddRectFilled(a, b, color); // a solid color panel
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
            }
            if (ui->text.empty()) continue;
            const auto background = ui->color * glm::vec4(1, 1, 1, button && !ui->enabled ? .5f : 1.f);
            const float nominal = std::max(1.f, scale * ui->fontSize);
            const auto natural = font->CalcTextSizeA(nominal, FLT_MAX, 0, ui->text.c_str());
            const float fit = std::min({1.f, (button ? .9f : 1.f) * size.x / std::max(1.f, natural.x),
                                       size.y / std::max(1.f, natural.y)});
            const ImVec2 p{a.x + (size.x - natural.x * fit) * .5f, a.y + (size.y - natural.y * fit) * .5f};
            list->AddText(font, nominal * fit, p, tint(background), ui->text.c_str());
        }
    }
    list->PopClipRect();
}

} // namespace vke
