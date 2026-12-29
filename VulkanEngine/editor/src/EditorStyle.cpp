#include "EditorStyle.hpp"

#include <vke/Core.hpp>
#include <imgui_impl_vulkan.h>
#include <imgui_stdlib.h>

#include <cmath>
#include <numbers>
#include <filesystem>

namespace ui {
namespace {
ImFont* headingFont;
ImFont* titleFont;
}

ImFont* heading() {
    return headingFont;
}
ImFont* title() {
    return titleFont;
}

void initStyle() {
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    auto path = vke::assetPath("editor/Roboto-Medium.ttf");
    if (std::filesystem::exists(path)) {
        ImFontConfig cfg;
        static constexpr ImWchar glyphs[] = {0x20, 0x024F, 0x2000, 0x206F, 0};
        cfg.GlyphRanges = glyphs;
        cfg.OversampleH = 3;
        cfg.OversampleV = 2;
        io.FontDefault = io.Fonts->AddFontFromFileTTF(path.c_str(), 17, &cfg);
        headingFont = io.Fonts->AddFontFromFileTTF(path.c_str(), 20, &cfg);
        titleFont = io.Fonts->AddFontFromFileTTF(path.c_str(), 33, &cfg);
        ImGui_ImplVulkan_CreateFontsTexture();
    }

    auto& style = ImGui::GetStyle();
    style.WindowRounding = 9;
    style.PopupRounding = 7;
    style.ChildRounding = 5;
    style.FrameRounding = 5;
    style.GrabRounding = 4;
    style.ScrollbarRounding = 6;
    style.ScrollbarSize = 11;
    style.WindowPadding = {16, 14};
    style.FramePadding = {9, 6};
    style.ItemSpacing = {8, 8};
    style.ItemInnerSpacing = {6, 5};
    style.WindowTitleAlign = {0.04f, 0.5f};
    style.IndentSpacing = 17;
    style.WindowMinSize = {1, 1};
    auto set = [&](ImGuiCol key, ImU32 color) {
        style.Colors[key] = ImGui::ColorConvertU32ToFloat4(color);
    };
    set(ImGuiCol_Text, ink);
    set(ImGuiCol_TextDisabled, muted);
    set(ImGuiCol_WindowBg, panel);
    set(ImGuiCol_MenuBarBg, panel);
    set(ImGuiCol_PopupBg, IM_COL32(37, 39, 50, 255));
    set(ImGuiCol_Border, line);
    set(ImGuiCol_Separator, line);
    set(ImGuiCol_TitleBg, field);
    set(ImGuiCol_TitleBgActive, field);
    set(ImGuiCol_ScrollbarBg, 0);
    set(ImGuiCol_ScrollbarGrab, IM_COL32(75, 79, 93, 255));
    set(ImGuiCol_ScrollbarGrabHovered, muted);
    set(ImGuiCol_ScrollbarGrabActive, violet);
    for (auto c : {ImGuiCol_Button, ImGuiCol_Header, ImGuiCol_FrameBg}) set(c, field);
    for (auto c : {ImGuiCol_ButtonHovered, ImGuiCol_HeaderHovered, ImGuiCol_FrameBgHovered})
        set(c, IM_COL32(59, 62, 79, 255));
    for (auto c : {ImGuiCol_ButtonActive, ImGuiCol_HeaderActive, ImGuiCol_FrameBgActive})
        set(c, selected);
    set(ImGuiCol_CheckMark, violet);
    set(ImGuiCol_SliderGrab, violet);
    set(ImGuiCol_SliderGrabActive, ink);
    set(ImGuiCol_TextSelectedBg, IM_COL32(145, 117, 244, 145));
    set(ImGuiCol_ModalWindowDimBg, IM_COL32(5, 6, 12, 175));
}

void logo(ImDrawList* dl, ImVec2 p, float s) {
    auto v = [&](float x, float y) { return ImVec2{p.x + s * x, p.y + s * y}; };
    dl->AddQuadFilled(v(0, .1f), v(.29f, .1f), v(.64f, .89f), v(.36f, .89f), violet);
    dl->AddQuadFilled(v(.71f, .1f), v(1, .1f), v(.64f, .89f), v(.5f, .58f), ink);
    dl->AddTriangleFilled(v(.39f, .1f), v(.61f, .1f), v(.5f, .35f), mint);
}

void icon(Icon type, ImVec2 c, ImU32 col) {
    auto* dl = ImGui::GetWindowDrawList();
    auto p = [&](float x, float y) { return ImVec2{std::floor(c.x) + x, std::floor(c.y) + y}; };
    auto stroke = [&](float x, float y, float u, float v) { dl->AddLine(p(x, y), p(u, v), col, 1.6f); };
    auto rect = [&](float x, float y, float u, float v) {
        dl->AddRect(p(x, y), p(u, v), col, 1.5f, 0, 1.5f);
    };
    using enum Icon;
    switch (type) {
    case Cube:
        for (float s : {-1.f, 1.f}) {
            stroke(0, -8, 7 * s, -4);
            stroke(7 * s, -4, 7 * s, 4);
            stroke(7 * s, 4, 0, 8);
            stroke(7 * s, -4, 0, 0);
        }
        stroke(0, 0, 0, 8);
        break;
    case Sprite:
        rect(-7, -7, 7, 7);
        stroke(-7, 4, -2, -1);
        stroke(-2, -1, 5, 6);
        dl->AddCircleFilled(p(3, -3), 1.6f, col);
        break;
    case Camera:
        rect(-8, -5, 2, 5);
        stroke(2, -2, 7, -5);
        stroke(7, -5, 7, 5);
        stroke(7, 5, 2, 2);
        break;
    case Sun:
        dl->AddCircle(p(0, 0), 3.8f, col, 16, 1.5f);
        for (int i = 0; i < 8; ++i) {
            float a = i * std::numbers::pi_v<float> / 4, x = std::cos(a), y = std::sin(a);
            stroke(6 * x, 6 * y, 8 * x, 8 * y);
        }
        break;
    case Entity:
        dl->AddQuad(p(0, -7), p(7, 0), p(0, 7), p(-7, 0), col, 1.6f);
        break;
    case Code:
        for (float s : {-1.f, 1.f}) {
            stroke(4 * s, -4, 8 * s, 0);
            stroke(8 * s, 0, 4 * s, 4);
        }
        stroke(2, -7, -2, 7);
        break;
    case Folder:
        rect(-8, -4, 8, 6);
        stroke(-7, -6, -2, -6);
        stroke(-2, -6, 0, -4);
        break;
    case Search:
        dl->AddCircle(p(-2, -2), 5, col, 18, 1.7f);
        stroke(2, 2, 7, 7);
        break;
    case Grid:
        rect(-7, -7, 7, 7);
        for (float i : {-2.f, 2.f}) {
            stroke(i, -7, i, 7);
            stroke(-7, i, 7, i);
        }
        break;
    case Focus:
        for (float x : {-1.f, 1.f})
            for (float y : {-1.f, 1.f}) {
                stroke(x * 7, y * 7, x * 7, y * 3);
                stroke(x * 7, y * 7, x * 3, y * 7);
            }
        dl->AddCircle(p(0, 0), 3, col, 14, 1.5f);
        break;
    case Hierarchy:
        rect(-7, -7, -2, -2);
        stroke(-5, -1, -5, 6);
        stroke(-5, 5, 1, 5);
        rect(1, 2, 7, 8);
        stroke(-5, -3, 1, -3);
        rect(1, -6, 7, 0);
        break;
    case Inspector:
        for (int y : {-5, 0, 5}) {
            int x = y ? -3 : 3;
            stroke(-7, y, 7, y);
            dl->AddCircleFilled(p(x, y), 2.2f, col);
        }
        break;
    case Plus:
        stroke(-6, 0, 6, 0);
        stroke(0, -6, 0, 6);
        break;
    case Play:
        dl->AddTriangleFilled(p(-5, -7), p(7, 0), p(-5, 7), col);
        break;
    case Stop:
        dl->AddRectFilled(p(-6, -6), p(6, 6), col, 2);
        break;
    case Reload:
        dl->PathArcTo(p(0, 0), 6, 0.2f, 5.6f, 20);
        dl->PathStroke(col, 0, 1.7f);
        stroke(5, -8, 5, -3);
        stroke(5, -3, 0, -3);
        break;
    case Save:
        rect(-7, -7, 7, 7);
        rect(-4, 1, 4, 7);
        rect(-4, -7, 3, -3);
        break;
    case Console:
        stroke(-6, -5, -1, 0);
        stroke(-1, 0, -6, 5);
        stroke(0, 5, 7, 5);
        break;
    case Move:
        for (float s : {-1.f, 1.f}) {
            stroke(0, 0, s * 7, 0);
            stroke(0, 0, 0, s * 7);
            for (float d : {-2.f, 2.f}) {
                stroke(7 * s, 0, 5 * s, d);
                stroke(0, 7 * s, d, 5 * s);
            }
        }
        break;
    case Arrow:
        stroke(-7, 0, 7, 0);
        stroke(2, -5, 7, 0);
        stroke(7, 0, 2, 5);
        break;
    case Cursor:
        dl->AddTriangleFilled(p(-4, -7), p(6, 2), p(-4, 6), col);
        dl->AddLine(p(0, 1), p(3, 7), col, 2.4f);
        break;
    case Rotate:
        dl->PathArcTo(p(0, 0), 6.5f, -2.2f, 2.9f, 22);
        dl->PathStroke(col, 0, 1.7f);
        dl->AddTriangleFilled(p(-8, -7), p(-1, -8), p(-4, -2), col);
        break;
    case Scale:
        rect(-7, 1, -1, 7);
        stroke(0, 0, 6, -6);
        stroke(1, -7, 7, -7);
        stroke(7, -7, 7, -1);
        break;
    case Axes:
        stroke(-5, 5, -5, -7);
        stroke(-5, 5, 7, 5);
        stroke(-5, 5, 3, -2);
        dl->AddCircleFilled(p(-5, 5), 2.2f, col);
        break;
    case Prefab:
        dl->AddQuadFilled(p(0, -8), p(7, -4), p(0, 0), p(-7, -4), col);
        for (float s : {-1.f, 1.f}) {
            stroke(7 * s, -4, 7 * s, 4);
            stroke(7 * s, 4, 0, 8);
        }
        stroke(0, 0, 0, 8);
        break;
    case Pause:
        dl->AddRectFilled(p(-5, -6), p(-1, 6), col, 1);
        dl->AddRectFilled(p(2, -6), p(6, 6), col, 1);
        break;
    case Step:
        dl->AddTriangleFilled(p(-6, -6), p(3, 0), p(-6, 6), col);
        dl->AddRectFilled(p(4, -6), p(7, 6), col, 1);
        break;
    }
}

void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", text);
}

bool button(Icon type, const char* label, bool active, bool primary, float w, float h) {
    const auto text = ImGui::CalcTextSize(label, nullptr, true);
    if (!w) w = text.x ? text.x + 43 : h;
    ImGui::PushStyleColor(ImGuiCol_Button, primary ? violet : active ? selected : 0u);
    if (primary) {
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(197, 184, 255, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(151, 133, 239, 255));
    }
    ImGui::PushID(label);
    bool pressed = ImGui::Button("##action", {w, h});
    ImGui::PopID();
    ImGui::PopStyleColor(primary ? 3 : 1);
    auto a = ImGui::GetItemRectMin();
    float x = a.x + (w - (text.x ? text.x + 8 : 0)) / 2;
    float y = a.y + h / 2;
    auto color = primary ? base : active ? violet : ink;
    icon(type, {x, y}, color);
    if (text.x) ImGui::GetWindowDrawList()->AddText({x + 16, y - text.y / 2}, color, label);
    return pressed;
}

void beginPanel(const char* id, ImVec2 pos, ImVec2 size, ImVec2 padding, ImU32 background) {
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, background);
    ImGui::Begin(id, nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

void headingRow(Icon type, const char* label) {
    auto a = ImGui::GetCursorScreenPos();
    icon(type, {a.x + 10, a.y + 14}, violet);
    ImGui::Dummy({20, 28});
    ImGui::SameLine();
    ImGui::PushFont(heading());
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::PopFont();
}

void searchBox(const char* id, const char* placeholder, std::string& value, float width) {
    ImGui::SetNextItemWidth(width);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {31, 6});
    ImGui::InputTextWithHint(id, placeholder, &value, ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::PopStyleVar();
    auto p = ImGui::GetItemRectMin();
    icon(Icon::Search, {p.x + 15, p.y + 14}, muted);
}
} // namespace ui
