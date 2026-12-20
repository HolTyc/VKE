#include "EditorApp.hpp"
#include "EditorStyle.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>

using namespace vke;
using ui::Icon;

namespace {
constexpr float top = 48, status = 31, tools = 43, split = 4;
constexpr auto popupFlags = ImGuiPopupFlags_AnyPopup;

std::string lower(std::string text) {
    for (auto& ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return text;
}

void entityIcon(Entity& e, ImVec2 center) {
    if (e.has<CameraComponent>())
        ui::icon(Icon::Camera, center, ui::blue);
    else if (e.has<LightComponent>())
        ui::icon(Icon::Sun, center, ui::gold);
    else if (e.has<SpriteComponent>())
        ui::icon(Icon::Sprite, center, ui::mint);
    else if (e.has<MeshRendererComponent>())
        ui::icon(Icon::Cube, center, ui::violet);
    else
        ui::icon(Icon::Entity, center);
}

void divider(const char* id, ImVec2 pos, ImVec2 size, float& width, float direction) {
    ui::beginPanel(id, pos, size, {0, 0}, ui::base);
    ImGui::InvisibleButton("##resize", size);
    const bool vertical = size.x < size.y;
    if (ImGui::IsItemActive()) {
        auto delta = ImGui::GetIO().MouseDelta;
        width += direction * (vertical ? delta.x : delta.y);
    }
    if (ImGui::IsItemActive() || ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
        ImGui::GetWindowDrawList()->AddRectFilled(pos, {pos.x + size.x, pos.y + size.y}, ui::violet);
    }
    ImGui::End();
}

bool vectorRow(const char* name, glm::vec3& vec, int count, float speed, bool scale = false) {
    ImGui::PushID(name);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", name);
    ImGui::SameLine(90);
    const auto width = std::floor((ImGui::GetContentRegionAvail().x - 4 * (count - 1)) / count);
    bool changed = false;
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine(0, 4);
        const int axis = count == 1 ? 2 : i;
        ImGui::PushID(axis);
        auto p = ImGui::GetCursorScreenPos();
        ImGui::SetNextItemWidth(width);
        changed |= ImGui::DragFloat("##value", &vec[axis], speed, scale ? .001f : 0.f,
                                    scale ? 1000.f : 0.f, count == 1 ? "%.1f deg" : "%.2f");
        ImGui::GetWindowDrawList()->AddRectFilled({p.x + 2, p.y + 5}, {p.x + 5, p.y + 24}, ui::axes[axis],
                                                  2);
        ui::hint(axis == 0   ? "X   /   Ctrl-click to type"
                 : axis == 1 ? "Y   /   Ctrl-click to type"
                             : "Z   /   Ctrl-click to type");
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}
} // namespace

void EditorApp::drawWorkspace() {
    // Store the selection associated with the current undo step before any edits.
    if (!editing_) history_.select(selectionIndex());
    shortcuts();
    if (state_ != State::Edit) return;
    drawToolbar();
    if (state_ != State::Edit) return;

    const auto display = ImGui::GetIO().DisplaySize;
    const float w = std::max(940.f, display.x), h = std::max(620.f, display.y);
    leftWidth_ = std::clamp(leftWidth_, 206.f, std::min(w * .29f, 420.f));
    rightWidth_ = std::clamp(rightWidth_, 300.f, std::min(w * .36f, 510.f));
    bottomHeight_ = std::clamp(bottomHeight_, 180.f, h * .44f);
    const float left = std::round(leftWidth_), right = std::round(rightWidth_);
    const float bottom = bottom_ == Bottom::Hidden ? 0 : std::round(bottomHeight_);
    const float end = h - status, edge = w - right - split;
    const float middle = end - bottom - (bottom ? split : 0);
    const float x = left + split;
    viewport_.pos = {x, top + tools};
    viewport_.size = {edge - x, middle - top - tools};

    divider("##left", {left, top}, {split, middle - top}, leftWidth_, 1);
    divider("##right", {edge, top}, {split, end - top}, rightWidth_, -1);
    if (bottom) divider("##bottom", {0, middle}, {edge, split}, bottomHeight_, -1);

    ui::beginPanel("Hierarchy", {0, top}, {left, middle - top});
    drawHierarchy();
    ImGui::End();

    ui::beginPanel("##sceneTools", {x, top}, {edge - x, tools}, {9, 6});
    const bool compact = edge - x < 530;
    if (!compact) {
        ui::icon(scene().is2D ? Icon::Sprite : Icon::Cube, {x + 20, top + 21},
                 scene().is2D ? ui::mint : ui::violet);
        ImGui::SetCursorPosX(36);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(scene().is2D ? "Scene  /  2D" : "Scene  /  3D");
        ImGui::SameLine(0, 20);
    }
    if (ui::button(Icon::Move, compact ? "##move" : "Move", viewport_.handles))
        viewport_.handles = !viewport_.handles;
    ui::hint("Toggle move handles");
    ImGui::SameLine();
    if (ui::button(Icon::Grid, compact ? "##grid" : "Grid", viewport_.grid))
        viewport_.grid = !viewport_.grid;
    ui::hint("Show grid   G");
    ImGui::SameLine();
    ImGui::Checkbox("Snap", &viewport_.snap);
    ui::hint("Move in 0.5 unit steps   /   Hold Ctrl while dragging");
    ImGui::SameLine(edge - x - 79);
    if (ui::button(Icon::Focus, "##frame")) frameSelection();
    ui::hint("Frame selection   F");
    ImGui::SameLine();
    if (ui::button(Icon::Reload, "##home")) viewport_.reset(*scene().find(editorCamId_), scene().is2D);
    ui::hint("Reset editor camera   Home");
    ImGui::End();

    const auto before = selected_;
    editing_ |= viewport_.draw(renderer(), scene(), *scene().find(editorCamId_), selected_);
    if (selected_ != before) {
        filter_.clear();
        reveal_ = true;
    }

    ui::beginPanel("Inspector", {w - right, top}, {right, end - top});
    drawInspector();
    ImGui::End();

    assetFocus_ = false;
    if (bottom) {
        ui::beginPanel("##dock", {0, end - bottom}, {edge, bottom}, {12, 8});
        if (ui::button(Icon::Folder, "Project", bottom_ == Bottom::Project)) bottom_ = Bottom::Project;
        ImGui::SameLine();
        if (ui::button(Icon::Console, "Console", bottom_ == Bottom::Console)) bottom_ = Bottom::Console;
        ImGui::SameLine(edge - 42);
        if (ImGui::Button(" - ", {28, 28})) bottom_ = Bottom::Hidden;
        ui::hint("Hide panel   Ctrl+J");
        if (bottom_ == Bottom::Project) {
            ImGui::SameLine(230);
            assets_.draw();
            assetFocus_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        } else if (bottom_ == Bottom::Console)
            drawConsole();
        ImGui::End();
    }
    drawStatus();
}

void EditorApp::drawToolbar() {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {9, 15});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12, 6});
    const bool visible = ImGui::BeginMainMenuBar();
    ImGui::PopStyleVar(2);
    if (!visible) return;
    auto& io = ImGui::GetIO();
    ui::logo(ImGui::GetWindowDrawList(), {14, 11}, 26);
    ImGui::SetCursorPosX(48);
    ImGui::PushFont(ui::heading());
    ImGui::TextUnformatted("VKE");
    ImGui::PopFont();
    ImGui::SetCursorPosX(104);
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New Project...")) {
            selectDimension(scene().is2D);
            requestNewPopup_ = true;
        }
        if (ImGui::MenuItem("Open Project...", "Ctrl+O")) requestOpenPopup_ = true;
        if (ImGui::MenuItem("Save Scene", "Ctrl+S")) saveScene();
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) request(Action::Quit);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, history_.canUndo())) restoreEdit(false);
        if (ImGui::MenuItem("Redo", "Ctrl+Shift+Z", false, history_.canRedo())) restoreEdit(true);
        ImGui::Separator();
        ImGui::BeginDisabled(!selected_);
        drawSelectionMenu();
        ImGui::EndDisabled();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Create")) {
        drawCreateMenu();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Project", nullptr, bottom_ == Bottom::Project)) bottom_ = Bottom::Project;
        if (ImGui::MenuItem("Console", nullptr, bottom_ == Bottom::Console)) bottom_ = Bottom::Console;
        if (ImGui::MenuItem("Bottom panel", "Ctrl+J", bottom_ != Bottom::Hidden))
            bottom_ = bottom_ == Bottom::Hidden ? Bottom::Project : Bottom::Hidden;
        ImGui::MenuItem("Stats", nullptr, &showStats_);
        ImGui::MenuItem("Grid", "G", &viewport_.grid);
        if (ImGui::MenuItem("Reset camera", "Home"))
            viewport_.reset(*scene().find(editorCamId_), scene().is2D);
        if (ImGui::MenuItem("Reset panel sizes")) {
            leftWidth_ = 256;
            rightWidth_ = 340;
            bottomHeight_ = 206;
        }
        ImGui::Separator();
        bool demand = renderMode() == RenderMode::OnDemand;
        if (ImGui::MenuItem("Render on demand", nullptr, &demand))
            setRenderMode(demand ? RenderMode::OnDemand : RenderMode::Continuous);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        ImGui::TextDisabled("Scene controls");
        ImGui::TextUnformatted("Drag a colored arrow to move along one axis.");
        ImGui::TextUnformatted("Drag the center to move across the view.");
        ImGui::TextUnformatted("Hold Ctrl to snap to half units.");
        ImGui::TextUnformatted("Double-click an entity to frame it.");
        ImGui::Separator();
        ImGui::TextDisabled("Inspector");
        ImGui::TextUnformatted("Drag a number or Ctrl-click to type.");
        ImGui::TextUnformatted("Right-click a component header to remove it.");
        ImGui::Separator();
        ImGui::TextDisabled("Project");
        ImGui::TextUnformatted("Right-click an asset to add it to the scene.");
        ImGui::TextUnformatted("Double-click a scene to open it.");
        ImGui::TextUnformatted("F5 starts Play. Esc restores the edit.");
        ImGui::EndMenu();
    }
    ImGui::SetCursorPos({io.DisplaySize.x * .5f - 45, 8});
    bool play = ui::button(Icon::Play, "Play", false, true, 90, 31);
    ui::hint("Play scene   F5");
    ImGui::SetCursorPos({io.DisplaySize.x * .5f + 53, 8});
    if (ui::button(Icon::Reload, "##reload")) reloadScripts();
    ui::hint("Reload scripts   Ctrl+R");
    float right = io.DisplaySize.x - 112;
    const auto name = currentScene_.filename().string();
    auto* dl = ImGui::GetWindowDrawList();
    const float minX = io.DisplaySize.x * .5f + 105;
    float sceneX = right - ImGui::CalcTextSize(name.c_str()).x;
    dl->PushClipRect({minX, 0}, {right, top}, true);
    dl->AddText({sceneX, 15}, ui::ink, name.c_str());
    const std::string project = project_.name + "   /   ";
    dl->AddText({sceneX - ImGui::CalcTextSize(project.c_str()).x, 15}, ui::muted, project.c_str());
    dl->PopClipRect();
    if (dirty()) dl->AddCircleFilled({right + 7, 23}, 3, ui::gold);
    ImGui::SetCursorPos({right + 18, 8});
    if (ui::button(Icon::Save, "Save", false, false, 82)) saveScene();
    ui::hint("Save scene   Ctrl+S");
    ImGui::EndMainMenuBar();
    if (play) enterPlay();
}

void EditorApp::drawCreateMenu() {
    auto add = [&](const char* name) -> Entity& {
        auto& e = scene().createEntity(name);
        selected_ = e.id();
        reveal_ = true;
        filter_.clear();
        if (scene().is2D) e.transform().position = scene().find(editorCamId_)->transform().position;
        return e;
    };
    const auto before = selected_;
    if (ImGui::MenuItem("Empty Entity")) add("Entity");
    ImGui::Separator();
    if (scene().is2D) {
        if (ImGui::MenuItem("Sprite")) add("Sprite").add<SpriteComponent>();
    } else {
        for (auto [name, primitive] : {std::pair{"Cube", Primitive::Cube},
                                       {"Sphere", Primitive::Sphere},
                                       {"Plane", Primitive::Plane}}) {
            if (ImGui::MenuItem(name))
                add(name).add<MeshRendererComponent>().mesh = renderer().primitive(primitive);
        }
        if (ImGui::MenuItem("Light")) {
            Entity& light = add("Light");
            light.transform().position.y = 3;
            light.add<LightComponent>();
        }
    }
    if (ImGui::MenuItem("Camera"))
        add("Camera").add<CameraComponent>().primary = scene().primaryCamera() == nullptr;
    if (selected_ != before) commitEdit();
}

void EditorApp::drawSelectionMenu() {
    if (ImGui::MenuItem("Frame selection", "F")) frameSelection();
    if (ImGui::MenuItem("Rename", "F2")) rename_ = true;
    if (ImGui::MenuItem("Duplicate", "Ctrl+D")) duplicateSelection();
    if (ImGui::MenuItem("Delete", "Del")) deleteSelection();
}

void EditorApp::drawHierarchy() {
    ui::headingRow(Icon::Hierarchy, "Hierarchy");
    ImGui::SameLine(ImGui::GetWindowWidth() - 44);
    if (ui::button(Icon::Plus, "##add", true)) ImGui::OpenPopup("##createEntity");
    ui::hint("Create entity");
    if (ImGui::BeginPopup("##createEntity")) {
        drawCreateMenu();
        ImGui::EndPopup();
    }
    ui::searchBox("##filter", "Find entity", filter_, -1);
    ImGui::Spacing();
    ImGui::BeginChild("##entities");
    const auto query = lower(filter_);
    int matches = 0;
    // A context action can change the entity vector. Draw its popup after the loop.
    for (const auto& ptr : scene().entities()) {
        auto& e = *ptr;
        if (e.id() == editorCamId_ || (!query.empty() && lower(e.name).find(query) == std::string::npos))
            continue;
        ++matches;
        ImGui::PushID(static_cast<int>(e.id()));
        const auto p = ImGui::GetCursorScreenPos();
        const bool current = selected_ == e.id();
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleColor(ImGuiCol_Header, ui::selected);
        if (ImGui::Selectable("##entity", current, ImGuiSelectableFlags_AllowDoubleClick, {0, 25}))
            selected_ = e.id();
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            frameSelection();
        const bool context = ImGui::IsItemClicked(ImGuiMouseButton_Right);
        if (current && reveal_) ImGui::SetScrollHereY();
        entityIcon(e, {p.x + 14, p.y + 12});
        auto* dl = ImGui::GetWindowDrawList();
        bool scripted = e.has<ScriptComponent>();
        dl->PushClipRect({p.x + 30, p.y}, {p.x + width - (scripted ? 28 : 0), p.y + 25}, true);
        dl->AddText({p.x + 30, p.y + 4}, ui::ink, e.name.empty() ? "Unnamed" : e.name.c_str());
        dl->PopClipRect();
        if (scripted) ui::icon(Icon::Code, {p.x + width - 12, p.y + 12}, ui::muted);
        ui::hint(e.name.c_str());
        ImGui::PopID();
        if (context) {
            selected_ = e.id();
            ImGui::OpenPopup("##entityActions");
        }
    }
    reveal_ = false;
    if (!matches) ImGui::TextDisabled(query.empty() ? "Use + to add an entity." : "No matching entities");
    if (ImGui::BeginPopup("##entityActions")) {
        drawSelectionMenu();
        ImGui::EndPopup();
    }
    ImGui::EndChild();
}

void EditorApp::drawInspector() {
    ui::headingRow(Icon::Inspector, "Inspector");
    ImGui::Separator();
    auto* e = scene().find(selected_);
    if (!e) {
        ImGui::Spacing();
        ImGui::TextDisabled("Nothing selected");
        ImGui::TextWrapped("Click an object in the scene or choose one in the hierarchy.");
        return;
    }
    ImGui::BeginChild("##properties");
    ImGui::PushID(static_cast<int>(e->id()));
    if (inspected_ != e->id()) {
        inspected_ = e->id();
        ImGui::SetScrollY(0);
    }
    if (rename_) {
        ImGui::SetScrollY(0);
        ImGui::SetKeyboardFocusHere();
        rename_ = false;
    }
    ImGui::SetNextItemWidth(-1);
    editing_ |=
        ImGui::InputTextWithHint("##name", "Entity name", &e->name, ImGuiInputTextFlags_AutoSelectAll);
    ImGui::Spacing();
    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        auto& t = e->transform();
        const bool flat = scene().is2D;
        editing_ |= vectorRow("Position", t.position, flat ? 2 : 3, .05f);
        if (!flat || !e->has<CameraComponent>() || e->has<SpriteComponent>()) {
            editing_ |= vectorRow("Rotation", t.rotation, flat ? 1 : 3, .5f);
            editing_ |= vectorRow("Scale", t.scale, flat ? 2 : 3, .05f, !flat);
        }
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6, 6});
    editing_ |= editorGui()->drawComponentFields(*this, *e, 90);
    ImGui::PopStyleVar();
    ImGui::PopID();
    ImGui::EndChild();
}

void EditorApp::drawConsole() {
    if (ImGui::SmallButton("Clear")) console_.clear();
    ImGui::BeginChild("##console_lines", {0, 0}, 0, ImGuiWindowFlags_HorizontalScrollbar);
    for (const std::string& line : console_) {
        bool failed = line.find("failed") != std::string::npos;
        ImGui::PushStyleColor(ImGuiCol_Text, failed ? ui::coral : ui::ink);
        ImGui::TextUnformatted(line.c_str());
        ImGui::PopStyleColor();
    }
    if (consoleToBottom_) {
        ImGui::SetScrollHereY(1);
        consoleToBottom_ = false;
    }
    ImGui::EndChild();
}

void EditorApp::drawStatus() {
    const auto& io = ImGui::GetIO();
    const auto size = io.DisplaySize;
    ui::beginPanel("##status", {0, size.y - status}, {size.x, status}, {14, 7}, ui::base);
    auto* dl = ImGui::GetWindowDrawList();
    auto p = ImGui::GetCursorScreenPos();
    dl->AddCircleFilled({p.x + 5, p.y + 8}, 4, dirty() ? ui::gold : ui::mint);
    ImGui::SetCursorPosX(30);
    ImGui::TextUnformatted(dirty() ? "Unsaved changes" : "Saved");
    ImGui::SameLine(185);
    if (bottom_ == Bottom::Hidden) {
        if (ImGui::SmallButton("Show panel")) bottom_ = Bottom::Project;
    } else
        ImGui::TextDisabled("%s", scene().is2D
                                      ? "Right drag to pan     Scroll to zoom     F to frame"
                                      : "RMB + WASD / QE to fly     Scroll to dolly     F to frame");
    if (showStats_) {
        ImGui::SameLine(size.x - 263);
        ImGui::TextDisabled("%zu entities     %.0f FPS     %.1f ms", scene().entities().size() - 1,
                            io.Framerate, 1000.f / std::max(io.Framerate, 1.f));
    }
    ImGui::End();
}

void EditorApp::frameSelection() {
    if (auto* e = scene().find(selected_)) viewport_.frame(*scene().find(editorCamId_), *e, scene().is2D);
}

void EditorApp::duplicateSelection() {
    auto* e = scene().find(selected_);
    if (!e) return;
    auto& copy = scene().createEntity(e->name + " Copy");
    copy.transform() = e->transform();
    copy.transform().position.x += .5f;
    if (auto* c = e->get<CameraComponent>()) copy.add<CameraComponent>(*c).primary = false;
    if (auto* l = e->get<LightComponent>()) copy.add<LightComponent>(*l);
    if (auto* m = e->get<MeshRendererComponent>()) copy.add<MeshRendererComponent>(*m);
    if (auto* s = e->get<SpriteComponent>()) copy.add<SpriteComponent>(*s);
    if (auto* scripts = e->get<ScriptComponent>()) {
        auto& slots = copy.add<ScriptComponent>().slots;
        for (auto& slot : scripts->slots) {
            scripts_.captureProps(slot);
            slots.push_back(ScriptSlot{slot.type, slot.props});
            scripts_.instantiateSlot(copy, slots.back());
        }
    }
    selected_ = copy.id();
    reveal_ = true;
    filter_.clear();
    commitEdit();
}

void EditorApp::deleteSelection() {
    if (!selected_) return;
    renderer().waitIdle();
    scene().destroyEntity(selected_);
    selected_ = 0;
    commitEdit();
}

void EditorApp::shortcuts() {
    const auto& io = ImGui::GetIO();
    if (ImGui::IsPopupOpen(nullptr, popupFlags) || window().cursorCaptured() || viewport_.dragging())
        return;
    auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    if (io.KeyCtrl && pressed(ImGuiKey_S)) saveScene();
    if (io.WantTextInput || ImGui::IsAnyItemActive()) return;
    if (io.KeyCtrl) {
        if (pressed(ImGuiKey_R)) reloadScripts();
        if (pressed(ImGuiKey_O)) requestOpenPopup_ = true;
        if (pressed(ImGuiKey_J)) bottom_ = bottom_ == Bottom::Hidden ? Bottom::Project : Bottom::Hidden;
        if (pressed(ImGuiKey_Z)) restoreEdit(io.KeyShift);
        if (pressed(ImGuiKey_Y)) restoreEdit(true);
        if (pressed(ImGuiKey_D) && !assetFocus_) duplicateSelection();
    } else {
        if (pressed(ImGuiKey_F5)) enterPlay();
        if (pressed(ImGuiKey_G)) viewport_.grid = !viewport_.grid;
        if (pressed(ImGuiKey_Home)) viewport_.reset(*scene().find(editorCamId_), scene().is2D);
        if (pressed(ImGuiKey_F)) frameSelection();
        if (pressed(ImGuiKey_F2) && !assetFocus_ && selected_) rename_ = true;
        if (pressed(ImGuiKey_Delete) && !assetFocus_) deleteSelection();
    }
}
