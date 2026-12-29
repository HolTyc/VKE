#pragma once

#include <imgui.h>
#include <string>

namespace ui {
constexpr ImU32 base = IM_COL32(23, 24, 31, 255);
constexpr ImU32 panel = IM_COL32(31, 33, 42, 255);
constexpr ImU32 field = IM_COL32(43, 46, 58, 255);
constexpr ImU32 line = IM_COL32(54, 57, 70, 255);
constexpr ImU32 ink = IM_COL32(234, 236, 246, 255);
constexpr ImU32 muted = IM_COL32(161, 168, 189, 255);
constexpr ImU32 violet = IM_COL32(174, 157, 255, 255);
constexpr ImU32 mint = IM_COL32(98, 222, 182, 255);
constexpr ImU32 gold = IM_COL32(248, 193, 110, 255);
constexpr ImU32 coral = IM_COL32(255, 127, 139, 255);
constexpr ImU32 blue = IM_COL32(114, 178, 255, 255);
constexpr ImU32 selected = IM_COL32(66, 59, 97, 255);
constexpr ImU32 axes[] = {coral, mint, blue};

enum class Icon {
    Cube,
    Sprite,
    Camera,
    Sun,
    Entity,
    Code,
    Folder,
    Search,
    Grid,
    Focus,
    Hierarchy,
    Inspector,
    Plus,
    Play,
    Stop,
    Reload,
    Save,
    Console,
    Move,
    Arrow,
    Cursor,
    Rotate,
    Scale,
    Axes,
    Prefab,
    Pause,
    Step
};

void initStyle();
ImFont* heading();
ImFont* title();
void logo(ImDrawList* dl, ImVec2 min, float size);
void icon(Icon type, ImVec2 center, ImU32 color = muted);
void hint(const char* text);
bool button(Icon type, const char* label, bool active = false, bool primary = false, float width = 0,
            float height = 30);
void beginPanel(const char* id, ImVec2 pos, ImVec2 size, ImVec2 padding = {12, 10},
                ImU32 background = panel);
void headingRow(Icon type, const char* label);
void searchBox(const char* id, const char* placeholder, std::string& value, float width);
} // namespace ui
