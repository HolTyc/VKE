#include "EditorApp.hpp"
#include "EditorStyle.hpp"
#include "Recovery.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>

namespace fs = std::filesystem;
using ui::Icon;

namespace {
fs::path recentFile() {
    if (const char* dir = std::getenv("XDG_CONFIG_HOME"); dir && *dir)
        return fs::path(dir) / "vke/recent.txt";
    if (const char* home = std::getenv("HOME"); home && *home)
        return fs::path(home) / ".config/vke/recent.txt";
    return {};
}

// Small vector illustrations stay crisp without introducing image assets.
void landscape(ImDrawList* dl, ImVec2 origin) {
    auto p = [&](float x, float y) { return ImVec2{origin.x + x, origin.y + y}; };
    const ImU32 sky = IM_COL32(29, 73, 79, 255);
    dl->AddRectFilledMultiColor(p(0, 0), p(320, 144), IM_COL32(24, 49, 60, 255), sky, sky, sky);
    dl->AddCircleFilled(p(202, 61), 46, IM_COL32(95, 249, 199, 18), 48);
    dl->AddCircleFilled(p(202, 61), 35, IM_COL32(95, 249, 199, 30), 48);
    dl->AddCircleFilled(p(202, 61), 26, IM_COL32(168, 251, 209, 255), 48);
    for (int i = 1; i <= 27; ++i)
        dl->AddCircleFilled(p((i * 61) % 316, (i * i * 13) % 70 + 4), i % 4 ? .8f : 1.4f,
                            IM_COL32(184, 239, 231, 140));
    auto mountain = [&](float x, float y, float w, ImU32 color) {
        dl->AddTriangleFilled(p(x - w, 144), p(x, y), p(x + w, 144), color);
    };
    for (int i = 0; i < 6; ++i) mountain(i * 65, 45 + (i * 19) % 47, 98, IM_COL32(47, 113, 109, 255));
    for (int i = 0; i < 5; ++i) mountain(i * 91 - 13, 74 + (i * 17) % 36, 95, IM_COL32(31, 83, 86, 255));
    for (int i = 0; i < 46; ++i) {
        float x = i * 7, y = 131 - 14 * std::cos(i * .31f);
        dl->AddTriangleFilled(p(x - 12, 144), p(x, y - (i * 11) % 24), p(x + 12, 144),
                              IM_COL32(19, 53, 60, 255));
    }
    auto platform = [&](float x, float y, float w) {
        dl->AddRectFilled(p(x, y), p(x + w, 144), IM_COL32(13, 36, 45, 255));
        dl->AddRectFilled(p(x, y), p(x + w, y + 5), ui::mint);
        for (int i = 0; i < w - 10; i += 9)
            dl->AddRectFilled(p(x + i, y + 5), p(x + i + 9, y + 8 + (i * 7) % 13),
                              IM_COL32(26, 107, 96, 255));
    };
    platform(0, 106, 119);
    platform(165, 122, 57);
    platform(248, 90, 72);
    dl->AddRectFilled(p(81, 84), p(101, 106), ui::ink, 3);
    for (int x : {90, 96}) dl->AddRectFilled(p(x, 89), p(x + 2, 95), ui::base);
    for (int i = 0; i < 4; ++i) {
        float x = 132 + i * 18, y = 78 + (i - 1.5f) * (i - 1.5f) * 5;
        dl->AddQuadFilled(p(x, y - 5), p(x + 4, y), p(x, y + 5), p(x - 4, y), ui::gold);
    }
}

void diorama(ImDrawList* dl, ImVec2 origin) {
    auto p = [&](float x, float y) { return ImVec2{origin.x + x, origin.y + y}; };
    const ImU32 sky = IM_COL32(68, 58, 116, 255), top = IM_COL32(44, 40, 77, 255);
    dl->AddRectFilledMultiColor(p(0, 0), p(320, 144), top, top, sky, sky);
    for (int i = -8; i < 12; ++i) {
        float x = i * 40;
        for (int s : {-1, 1}) dl->AddLine(p(x, 0), p(x + 288 * s, 144), IM_COL32(176, 163, 250, 42));
    }
    auto block = [&](float x, float y, float w, float h, ImU32 a, ImU32 b, ImU32 c) {
        auto l = p(x - w, y), r = p(x + w, y), f = p(x, y + w * .5f), bottom = p(x, y + w * .5f + h);
        dl->AddQuadFilled(l, p(x, y - w * .5f), r, f, a);
        dl->AddQuadFilled(l, f, bottom, p(x - w, y + h), b);
        dl->AddQuadFilled(f, r, p(x + w, y + h), bottom, c);
    };
    const ImU32 light = IM_COL32(206, 194, 255, 255), mid = IM_COL32(144, 121, 248, 255);
    const ImU32 dark = IM_COL32(88, 65, 191, 255), shade = IM_COL32(50, 41, 108, 255);
    block(160, 88, 92, 9, IM_COL32(103, 87, 189, 255), dark, shade);
    for (int i = 1; i < 4; ++i) {
        float d = i * 23;
        dl->AddLine(p(160 - d, 42 + d / 2), p(252 - d, 88 + d / 2), mid);
        dl->AddLine(p(160 + d, 42 + d / 2), p(68 + d, 88 + d / 2), mid);
    }
    block(116, 73, 19, 21, light, mid, dark);
    block(202, 80, 20, 19, light, mid, dark);
    block(159, 42, 38, 43, light, mid, dark);
    block(159, 103, 13, 14, ui::ink, ui::violet, mid);
    block(243, 42, 11, 12, light, mid, dark);
    block(70, 55, 9, 10, light, mid, dark);
    dl->AddCircleFilled(p(110, 25), 7, ui::mint, 18);
    dl->AddCircleFilled(p(260, 104), 5, ui::violet, 18);
}

bool projectCard(bool flat) {
    const auto a = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10);
    bool pressed = ImGui::Button(flat ? "##2d" : "##3d", {320, 224});
    ImGui::PopStyleVar();
    const auto end = ImGui::GetItemRectMax();
    auto* dl = ImGui::GetWindowDrawList();
    const auto accent = flat ? ui::mint : ui::violet;
    dl->PushClipRect({a.x + 1, a.y + 1}, {end.x - 1, a.y + 144}, true);
    if (flat)
        landscape(dl, a);
    else
        diorama(dl, a);
    dl->PopClipRect();
    dl->AddRect(a, end, ImGui::IsItemHovered() ? accent : ui::line, 9, 0, 1.5f);
    dl->AddText(ui::heading(), 20, {a.x + 18, a.y + 159}, ui::ink,
                flat ? "New 2D Project" : "New 3D Project");
    dl->AddText({a.x + 18, a.y + 186}, ui::muted, flat ? "Sprites and layers" : "Meshes and lighting");
    ui::icon(Icon::Arrow, {end.x - 28, end.y - 40}, accent);
    return pressed;
}

void centerPopup(float width) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({size.x / 2, size.y / 2}, ImGuiCond_Always, {.5f, .5f});
    ImGui::SetNextWindowSize({width, 0});
    ImGui::SetNextWindowSizeConstraints({width, 100}, {width, size.y - 28});
}
} // namespace

void EditorApp::loadRecentProjects() {
    std::ifstream in(recentFile());
    std::error_code ec;
    for (std::string path; recent_.size() < 4 && std::getline(in, path);)
        if (fs::is_regular_file(fs::path(path) / "project.json", ec)) recent_.emplace_back(path);
}

void EditorApp::rememberProject() {
    std::erase(recent_, project_.dir);
    recent_.insert(recent_.begin(), project_.dir);
    if (recent_.size() > 4) recent_.resize(4);
    const auto path = recentFile();
    if (path.empty()) return;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path);
    for (auto& dir : recent_) out << dir.string() << '\n';
}

void EditorApp::drawNoProjectWindow() {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    auto* bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilledMultiColor({0, 0}, size, ui::base, IM_COL32(29, 28, 44, 255), ui::base, ui::base);
    for (int y = 14; y < size.y; y += 28)
        for (int x = 14; x < size.x; x += 28)
            bg->AddCircleFilled({float(x), float(y)}, 1, IM_COL32(171, 170, 215, 28), 6);

    const float h = std::min(size.y - 28, 444.f + (recent_.empty() ? 0.f : 39.f + recent_.size() * 35) +
                                              (errorMessage_.empty() ? 0.f : 64.f));
    ImGui::SetNextWindowPos({size.x / 2, size.y / 2}, ImGuiCond_Always, {.5f, .5f});
    ImGui::SetNextWindowSize({716, h});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {28, 26});
    ImGui::Begin("##launcher", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    auto p = ImGui::GetCursorScreenPos();
    ui::logo(ImGui::GetWindowDrawList(), {p.x, p.y + 2}, 36);
    ImGui::SetCursorPosX(76);
    ImGui::PushFont(ui::title());
    ImGui::TextUnformatted("VKE Editor");
    ImGui::PopFont();
    ImGui::SetCursorPosY(78);
    ImGui::TextDisabled("Start a project and build it yourself, with an AI agent, or both.");
    ImGui::SetCursorPosY(114);
    for (bool flat : {true, false}) {
        if (!flat) ImGui::SameLine(0, 20);
        if (projectCard(flat)) {
            selectDimension(flat);
            requestNewPopup_ = true;
        }
    }
    ImGui::SetCursorPosY(356);
    ImGui::PushStyleColor(ImGuiCol_Button, ui::line);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7);
    if (ImGui::Button("Open Existing Project", {660, 48})) requestOpenPopup_ = true;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ui::icon(Icon::Folder, {p.x + 242, p.y + 354}, ui::ink);
    if (!recent_.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("Recent projects");
        ImGui::Separator();
        for (int i = 0; i < int(recent_.size()); ++i) {
            const auto& dir = recent_[i];
            ImGui::PushID(i);
            auto row = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##recent", false, 0, {660, 27})) request(Action::OpenProject, dir);
            ui::icon(Icon::Folder, {row.x + 10, row.y + 13}, ui::violet);
            auto* dl = ImGui::GetWindowDrawList();
            dl->PushClipRect(row, {row.x + 205, row.y + 27}, true);
            dl->AddText({row.x + 30, row.y + 5}, ui::ink, dir.filename().c_str());
            dl->PopClipRect();
            dl->PushClipRect({row.x + 215, row.y}, {row.x + 660, row.y + 27}, true);
            dl->AddText({row.x + 215, row.y + 5}, ui::muted, dir.parent_path().c_str());
            dl->PopClipRect();
            ui::hint(dir.c_str());
            ImGui::PopID();
        }
    }
    if (!errorMessage_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::coral);
        ImGui::TextWrapped("%s", errorMessage_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::End();
}

void EditorApp::selectDimension(bool is2D) {
    newProject2D_ = is2D;
    templateIdx_ = -1;
    for (int i = 0; i < static_cast<int>(templates_.size()); ++i) {
        const auto& t = templates_[i];
        if (t.is2D != is2D) continue;
        if (templateIdx_ < 0 || t.title == "Basic 3D") templateIdx_ = i;
    }
}

void EditorApp::drawProjectDialogs() {
    if (requestNewPopup_) {
        ImGui::OpenPopup("New Project");
        requestNewPopup_ = false;
    }
    if (requestOpenPopup_) {
        ImGui::OpenPopup("Open Project");
        requestOpenPopup_ = false;
    }
    constexpr auto flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove;
    auto cancel = [] {
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {104, 32}) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
    };
    std::error_code ec;
    centerPopup(550);
    if (ImGui::BeginPopupModal("New Project", nullptr, flags)) {
        for (bool flat : {true, false}) {
            if (!flat) ImGui::SameLine();
            if (ui::button(flat ? Icon::Sprite : Icon::Cube, flat ? "2D" : "3D", flat == newProject2D_,
                           false, 90))
                selectDimension(flat);
        }
        ImGui::TextDisabled("Project name");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##name", &newProjectName_, ImGuiInputTextFlags_AutoSelectAll);
        ImGui::TextDisabled("Template");
        if (templateIdx_ >= 0) {
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##template", templates_[templateIdx_].title.c_str())) {
                for (int i = 0; i < int(templates_.size()); ++i) {
                    const auto& t = templates_[i];
                    if (t.is2D == newProject2D_ && ImGui::Selectable(t.title.c_str(), i == templateIdx_))
                        templateIdx_ = i;
                }
                ImGui::EndCombo();
            }
            ImGui::TextWrapped("%s", templates_[templateIdx_].description.c_str());
        } else
            ImGui::TextUnformatted("No templates found in editor/templates.");
        ImGui::TextDisabled("Parent folder");
        browser_.draw("new_project", std::clamp(ImGui::GetIO().DisplaySize.y - 494, 86.f, 184.f));
        const auto path = fs::path(browser_.path) / newProjectName_;
        const bool validName = newProjectName_.find_first_not_of(" \t") != std::string::npos &&
                               newProjectName_ != "." && newProjectName_ != ".." &&
                               newProjectName_.find_first_of("/\\\"$\x60") == std::string::npos;
        const char* warning = !validName                             ? "Choose a valid folder name."
                              : !fs::is_directory(browser_.path, ec) ? "Choose an existing parent folder."
                              : fs::exists(path, ec) && (!fs::is_directory(path, ec) || !fs::is_empty(path, ec))
                                  ? "This folder is already in use."
                                  : nullptr;
        if (warning)
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::gold), "%s", warning);
        else
            ImGui::TextDisabled("%s", path.c_str());
        ImGui::BeginDisabled(warning || templateIdx_ < 0);
        if (ui::button(Icon::Plus, "Create Project", false, true, 164, 32)) {
            request(Action::NewProject, browser_.path);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        cancel();
        ImGui::EndPopup();
    }
    centerPopup(550);
    if (ImGui::BeginPopupModal("Open Project", nullptr, flags)) {
        ImGui::TextDisabled("Choose the folder containing project.json");
        browser_.draw("open_project", 260);
        bool valid = fs::is_regular_file(fs::path(browser_.path) / "project.json", ec);
        ImGui::TextDisabled("%s", valid ? "Project found" : "No project.json in this folder");
        ImGui::BeginDisabled(!valid);
        if (ui::button(Icon::Folder, "Open Project", false, true, 164, 32)) {
            request(Action::OpenProject, browser_.path);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        cancel();
        ImGui::EndPopup();
    }
    drawProjectSettings();
    if (!recovered_.empty() && state_ == State::Edit) {
        if (!ImGui::IsPopupOpen("Recover changes")) ImGui::OpenPopup("Recover changes");
        centerPopup(450);
        if (ImGui::BeginPopupModal("Recover changes", nullptr, flags)) {
            ImGui::TextWrapped("The editor closed before changes to %s were saved. Restore them?",
                               currentScene_.filename().c_str());
            ImGui::TextDisabled("Undo returns to the saved scene.");
            const bool restore = ui::button(Icon::Reload, "Restore", false, true, 112, 32);
            ImGui::SameLine();
            const bool discard = ImGui::Button("Discard", {112, 32});
            if (restore || discard) {
                if (discard) recovery::clear(project_.dir, currentScene_);
                else if (replaceScene(recovered_, selectedUuids())) commitEdit();
                recovered_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    if (confirm_) {
        ImGui::OpenPopup("Unsaved changes");
        confirm_ = false;
    }
    centerPopup(450);
    if (ImGui::BeginPopupModal("Unsaved changes", nullptr, flags)) {
        ImGui::TextWrapped("Save your changes to %s before continuing?",
                           currentScene_.filename().c_str());
        if (!errorMessage_.empty()) ImGui::TextWrapped("%s", errorMessage_.c_str());
        if (ui::button(Icon::Save, "Save", false, true, 112, 32) && saveScene()) {
            ImGui::CloseCurrentPopup();
            proceed();
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard", {112, 32})) {
            recovery::clear(project_.dir, currentScene_);
            ImGui::CloseCurrentPopup();
            proceed();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {112, 32}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            pending_ = Action::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
