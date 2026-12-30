#include "vke/GameInspector.hpp"

#include "vke/Components.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <climits>
#include <cmath>

namespace vke {

bool drawAnimationInspector(SpriteAnimationComponent& animation) {
    bool changed = false;
    ImGui::PushID("sheet");
    if (ImGui::BeginCombo("Preview", animation.clip.c_str())) {
        for (auto& [name, clip] : animation.clips)
            if (ImGui::Selectable(name.c_str(), animation.clip == name)) {
                animation.play(name, true);
                changed = true;
            }
        ImGui::EndCombo();
    }
    // Text being typed in this popup is not a property until Add is pressed.
    static std::string name;
    if (ImGui::Button("+ New clip")) {
        name.clear();
        ImGui::OpenPopup("Clip name");
    }
    if (ImGui::BeginPopup("Clip name")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("Name", &name, ImGuiInputTextFlags_EnterReturnsTrue);
        const bool valid = !name.empty() && !animation.clips.contains(name);
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Add") || (valid && enter)) {
            animation.clips.emplace(name, SpriteClip{});
            animation.play(name);
            ImGui::CloseCurrentPopup();
            changed = true;
        }
        ImGui::EndDisabled();
        if (!name.empty() && !valid) ImGui::TextDisabled("This name is in use.");
        ImGui::EndPopup();
    }
    if (auto it = animation.clips.find(animation.clip); it != animation.clips.end()) {
        auto& clip = it->second;
        const int end = int(std::clamp<int64_t>(int64_t(animation.columns) * animation.rows, 1, INT_MAX));
        ImGui::SameLine();
        ImGui::TextDisabled("Frame %d of %d", animation.frame() + 1, end);
        changed |= ImGui::DragInt("First", &clip.first, 1, 0, end - 1, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("Frame numbers start at zero in the upper left.");
        changed |= ImGui::DragInt("Count", &clip.count, 1, 1, end - std::clamp(clip.first, 0, end - 1), "%d",
                                  ImGuiSliderFlags_AlwaysClamp);
        changed |= ImGui::DragFloat("FPS", &clip.fps, .1f, .01f, 240, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        changed |= ImGui::Checkbox("Loop", &clip.loop);
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove clip")) {
            animation.clips.erase(it);
            animation.clip = animation.clips.empty() ? "" : animation.clips.begin()->first;
            animation.time = 0;
            changed = true;
        }
    }
    ImGui::PopID();
    return changed;
}

namespace {

// A single active item covers the grid. Dragging a brush across many cells
// makes one undo record. Only cells visible inside the scroller are drawn.
bool paint(TilemapComponent& map, char brush, int columns) {
    bool changed = false;
    const int rows = static_cast<int>(map.rows.size());
    const float cell = std::clamp((ImGui::GetContentRegionAvail().x - 18) / columns, 12.f, 26.f);
    ImGui::BeginChild("Tiles", {0, std::min(rows * cell + 24, 240.f)}, ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_HorizontalScrollbar);
    const auto origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("Canvas", {columns * cell, rows * cell},
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const ImVec2 mouse = ImGui::GetMousePos();
    const int x = ImGui::IsMousePosValid() ? int(std::floor((mouse.x - origin.x) / cell)) : -1;
    const int y = ImGui::IsMousePosValid() ? int(std::floor((mouse.y - origin.y) / cell)) : -1;
    auto* storage = ImGui::GetStateStorage();
    const auto prevX = ImGui::GetID("lastX"), prevY = ImGui::GetID("lastY");
    if (ImGui::IsItemActive() && x >= 0 && x < columns && y >= 0 && y < rows) {
        const char mark = ImGui::IsMouseDown(ImGuiMouseButton_Right) ? '.' : brush;
        const int x0 = storage->GetInt(prevX, -1), y0 = storage->GetInt(prevY, -1);
        const bool connect = !ImGui::IsItemActivated() && x0 >= 0 && x0 < columns && y0 >= 0 && y0 < rows;
        const int steps = connect ? std::max(std::abs(x0 - x), std::abs(y0 - y)) : 0;
        for (int step = 0; step <= steps; ++step) {
            const float t = float(step) / std::max(steps, 1);
            const int col = int(std::round(x + (x0 - x) * t)), row = int(std::round(y + (y0 - y) * t));
            auto& line = map.rows[row];
            if (col >= int(line.size())) {
                line.resize(columns, '.');
                changed = true;
            }
            if (line[col] != mark) {
                line[col] = mark;
                changed = true;
            }
        }
        storage->SetInt(prevX, x);
        storage->SetInt(prevY, y);
    } else {
        storage->SetInt(prevX, -1);
        storage->SetInt(prevY, -1);
    }
    auto* draw = ImGui::GetWindowDrawList();
    const auto lo = draw->GetClipRectMin(), hi = draw->GetClipRectMax();
    for (int r = std::max(0, int((lo.y - origin.y) / cell)); r < rows && origin.y + r * cell < hi.y; ++r) {
        const auto& line = map.rows[r];
        for (int c = std::max(0, int((lo.x - origin.x) / cell)); c < columns && origin.x + c * cell < hi.x; ++c) {
            const ImVec2 a{origin.x + c * cell, origin.y + r * cell}, b{a.x + cell - 1, a.y + cell - 1};
            const auto* tile = c < int(line.size()) ? map.tile(line[c]) : nullptr;
            const auto tint = tile ? ImGui::ColorConvertFloat4ToU32({tile->color.r, tile->color.g, tile->color.b, tile->color.a})
                                   : ImGui::GetColorU32(ImGuiCol_FrameBg);
            draw->AddRectFilled(a, b, tint);
            if (c == x && r == y && ImGui::IsItemHovered()) draw->AddRect(a, b, IM_COL32_WHITE);
        }
    }
    ImGui::EndChild();
    return changed;
}

} // namespace

bool drawTilemapInspector(TilemapComponent& map) {
    bool changed = false;
    ImGui::PushID("tilemap");
    int dimensions[2]{0, int(map.rows.size())};
    for (const auto& row : map.rows) dimensions[0] = std::max(dimensions[0], int(row.size()));
    static int desired[2];
    ImGui::Text("%d x %d", dimensions[0], dimensions[1]);
    ImGui::SameLine();
    if (ImGui::Button("Resize grid")) {
        desired[0] = dimensions[0];
        desired[1] = dimensions[1];
        ImGui::OpenPopup("Resize map");
    }
    if (ImGui::BeginPopup("Resize map")) {
        ImGui::TextUnformatted("Columns and rows");
        ImGui::InputInt2("##dimensions", desired);
        const bool valid = desired[0] > 0 && desired[1] > 0 && desired[0] <= 2048 && desired[1] <= 2048;
        if (!valid) ImGui::TextDisabled("Each side can be 1 to 2048 tiles.");
        else if (desired[0] < dimensions[0] || desired[1] < dimensions[1])
            ImGui::TextDisabled("This crops the right or bottom edge.");
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Apply")) {
            map.rows.resize(desired[1]);
            for (auto& row : map.rows) row.resize(desired[0], '.');
            dimensions[0] = desired[0];
            changed = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if (!dimensions[0]) {
        if (ImGui::Button("New 16 x 8 grid")) {
            map.rows.assign(8, std::string(16, '.'));
            map.legend.try_emplace("#", Tile{{.26f, .61f, .64f, 1}, true});
            changed = true;
        }
        ImGui::PopID();
        return changed;
    }

    auto* state = ImGui::GetStateStorage();
    const auto key = ImGui::GetID("Brush");
    char brush = char(state->GetInt(key, '.'));
    if (!map.tile(brush)) brush = map.legend.empty() || map.legend.begin()->first.empty() ? '.' : map.legend.begin()->first.front();
    if (ImGui::BeginCombo("Brush", std::string(1, brush).c_str())) {
        for (auto& [symbol, tile] : map.legend) {
            if (symbol.size() != 1) continue;
            ImGui::ColorButton(("##" + symbol).c_str(), {tile.color.r, tile.color.g, tile.color.b, tile.color.a});
            ImGui::SameLine();
            if (ImGui::Selectable(symbol.c_str(), symbol.front() == brush)) brush = symbol.front();
        }
        ImGui::EndCombo();
    }
    static char symbol[2]{};
    ImGui::SetNextItemWidth(40);
    ImGui::InputTextWithHint("##symbol", "A", symbol, sizeof(symbol));
    ImGui::SameLine();
    ImGui::BeginDisabled(symbol[0] < '!' || symbol[0] > '~' || symbol[0] == '.' || map.tile(symbol[0]));
    if (ImGui::Button("+ Add tile")) {
        map.legend.emplace(symbol, Tile{});
        brush = symbol[0];
        symbol[0] = '\0';
        changed = true;
    }
    ImGui::EndDisabled();
    state->SetInt(key, brush);
    if (auto it = map.legend.find(std::string(1, brush)); it != map.legend.end()) {
        changed |= ImGui::ColorEdit4("Tile", &it->second.color.r);
        changed |= ImGui::Checkbox("Solid", &it->second.solid);
        ImGui::SameLine();
        const bool used = std::any_of(map.rows.begin(), map.rows.end(), [&](const auto& row) { return row.find(brush) != row.npos; });
        ImGui::BeginDisabled(used);
        if (ImGui::SmallButton("Remove tile")) {
            map.legend.erase(it);
            brush = '.';
            changed = true;
        }
        ImGui::EndDisabled();
    }
    ImGui::TextDisabled("Drag to paint. Right drag to erase.");
    changed |= paint(map, brush, dimensions[0]);
    ImGui::PopID();
    return changed;
}

} // namespace vke
