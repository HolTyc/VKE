#include "EditorApp.hpp"
#include "EditorStyle.hpp"

#include <vke/File.hpp>
#include <imgui_stdlib.h>

#include <algorithm>
#include <sstream>

namespace {
std::string join(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& name : names) out += (out.empty() ? "" : ", ") + name;
    return out;
}

std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string name; std::getline(in, name, ',');) {
        const auto from = name.find_first_not_of(' '), to = name.find_last_not_of(' ');
        if (from != std::string::npos) out.push_back(name.substr(from, to - from + 1));
    }
    return out;
}

// Names nothing can press.
std::string unknown(const std::string& text) {
    const auto& known = vke::Input::bindings();
    for (const auto& name : split(text))
        if (std::find(known.begin(), known.end(), name) == known.end()) return name;
    return {};
}

void bindingField(const char* id, std::string& text) {
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 34);
    const std::string wrong = unknown(text);
    if (!wrong.empty()) ImGui::PushStyleColor(ImGuiCol_Text, ui::coral);
    ImGui::InputText("##names", &text);
    if (!wrong.empty()) {
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("There is no key or button called %s", wrong.c_str());
    }
    ImGui::SameLine(0, 4);
    if (ImGui::BeginCombo("##add", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge)) {
        for (const auto& name : vke::Input::bindings())
            if (ImGui::Selectable(name.c_str())) text += (text.empty() ? "" : ", ") + name;
        ImGui::EndCombo();
    }
    ImGui::PopID();
}
} // namespace

void EditorApp::drawProjectSettings() {
    if (openSettings_) {
        openSettings_ = false;
        watchProject(0, true);
        settingsDisk_.clear();
        if (!vke::readFile(project_.dir / "project.json", settingsDisk_)) {
            error("Cannot read project.json");
            return;
        }
        inputRows_.clear();
        for (const auto& action : project_.input)
            inputRows_.push_back({action.name, join(action.positive), join(action.negative)});
        gravity_ = project_.gravity;
        gameSize_ = {int(project_.width), int(project_.height)};
        gameFullscreen_ = project_.fullscreen;
        ImGui::OpenPopup("Project settings");
    }
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x / 2, display.y / 2}, ImGuiCond_Always, {.5f, .5f});
    ImGui::SetNextWindowSize({std::min(760.f, display.x - 40), 0});
    if (!ImGui::BeginPopupModal("Project settings", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize)) return;

    ImGui::TextUnformatted("Input actions");
    ImGui::TextDisabled("Scripts read them with input().axis(\"move_x\") or input().pressed(\"jump\").");
    int remove = -1;
    if (ImGui::BeginTable("##actions", 4, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Name", 0, .7f);
        ImGui::TableSetupColumn("Keys and buttons", 0, 1.5f);
        ImGui::TableSetupColumn("Opposite direction", 0, 1.5f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 30);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < inputRows_.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##name", &inputRows_[i].name);
            ImGui::TableNextColumn();
            bindingField("positive", inputRows_[i].positive);
            ImGui::TableNextColumn();
            bindingField("negative", inputRows_[i].negative);
            ImGui::TableNextColumn();
            if (ImGui::Button("x", {26, 0})) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (remove >= 0) inputRows_.erase(inputRows_.begin() + remove);
    if (ui::button(ui::Icon::Plus, "Add action")) inputRows_.push_back({});
    ImGui::Separator();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Gravity");
    ImGui::SameLine(110);
    ImGui::SetNextItemWidth(300);
    ImGui::DragScalarN("##gravity", ImGuiDataType_Float, &gravity_.x, scene().is2D ? 2 : 3, .05f, nullptr, nullptr, "%.2f");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Game window");
    ImGui::SameLine(110);
    ImGui::SetNextItemWidth(300);
    ImGui::InputInt2("##window", &gameSize_.x);
    ImGui::SameLine();
    ImGui::Checkbox("Start fullscreen", &gameFullscreen_);
    ImGui::Spacing();

    std::string problem;
    if (glm::any(glm::lessThan(gameSize_, glm::ivec2(160)))) problem = "The game window is too small";
    if (glm::any(glm::greaterThan(gameSize_, glm::ivec2(16384)))) problem = "The game window is too large";
    for (size_t i = 0; i < inputRows_.size(); ++i) {
        const auto& row = inputRows_[i];
        if (row.name.empty()) problem = "Every action needs a name";
        for (size_t k = 0; k < i; ++k)
            if (inputRows_[k].name == row.name) problem = row.name + " exists twice";
        for (const auto& text : {row.positive, row.negative})
            if (const auto name = unknown(text); !name.empty()) problem = "Unknown key or button: " + name;
    }
    ImGui::BeginDisabled(!problem.empty());
    if (ui::button(ui::Icon::Save, "Save", false, true, 112, 32)) {
        Project updated = project_;
        updated.input.clear();
        for (const auto& row : inputRows_) updated.input.push_back({row.name, split(row.positive), split(row.negative)});
        updated.gravity = gravity_;
        updated.width = gameSize_.x;
        updated.height = gameSize_.y;
        updated.fullscreen = gameFullscreen_;
        std::string message, current;
        if (!vke::readFile(project_.dir / "project.json", current) || current != settingsDisk_)
            error("Project settings changed on disk. Reopen Project settings to review them.");
        else if (updated.saveSettings(message)) {
            project_ = std::move(updated);
            acknowledgeFiles({"project.json"});
            log("Saved project settings");
        } else error("Save failed: " + message);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {112, 32}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    if (!problem.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", problem.c_str());
    }
    ImGui::EndPopup();
}
