#include "EditorApp.hpp"
#include "EditorStyle.hpp"

#include <imgui_stdlib.h>
#include <vke/Schema.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>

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
    else if (e.has<MeshRendererComponent>() || e.has<SkinnedMeshRendererComponent>())
        ui::icon(Icon::Cube, center, ui::violet);
    else if (e.has<PrefabLink>())
        ui::icon(Icon::Prefab, center, ui::blue);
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

// Several entities can share a script class but have different scripts in
// front of it. Match repeated slots by class and occurrence, never by index.
using SlotKey = std::pair<std::string, int>;
using SlotProps = std::map<SlotKey, std::vector<std::pair<std::string, PropValue>>>;
SlotProps snapshotScripts(Entity& entity, ScriptHost& scripts) {
    SlotProps values;
    std::map<std::string, int> count;
    if (auto* sc = entity.get<ScriptComponent>())
        for (auto& slot : sc->slots) {
            scripts.captureProps(slot);
            values[{slot.type, count[slot.type]++}] = slot.props;
        }
    return values;
}

void copyScriptEdits(Entity& dest, ScriptHost& scripts, const SlotProps& before, const SlotProps& after) {
    auto* sc = dest.get<ScriptComponent>();
    if (sc) {
        std::map<std::string, int> count;
        std::erase_if(sc->slots, [&](auto& slot) {
            const SlotKey key{slot.type, count[slot.type]++};
            if (!before.contains(key)) return false;
            if (!after.contains(key)) return true;
            if (before.at(key) == after.at(key)) return false;
            scripts.captureProps(slot);
            for (const auto& pair : after.at(key)) {
                const auto& original = before.at(key);
                if (std::find(original.begin(), original.end(), pair) != original.end()) continue;
                auto it = std::find_if(slot.props.begin(), slot.props.end(), [&](const auto& member) {
                    return member.first == pair.first;
                });
                if (it != slot.props.end()) *it = pair;
                else slot.props.push_back(pair);
            }
            scripts.applyProps(slot);
            return false;
        });
    }
    for (const auto& [key, values] : after) {
        if (before.contains(key)) continue;
        if (!sc) sc = &dest.add<ScriptComponent>();
        auto& slot = sc->slots.emplace_back();
        slot.type = key.first;
        slot.props = values;
        scripts.instantiateSlot(dest, slot);
    }
    if (sc && sc->slots.empty()) dest.remove<ScriptComponent>();
}
} // namespace

void EditorApp::drawWorkspace() {
    // Store the selection associated with the current undo step before any edits.
    thumbnails_->update();
    selection_.dropMissing(scene());
    if (!editing_) history_.select(selectedUuids());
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
    for (auto [tool, icon, id, hint] : {std::tuple{Tool::Select, Icon::Cursor, "##select", "Select   Q"},
                                        {Tool::Move, Icon::Move, "##move", "Move   W"},
                                        {Tool::Rotate, Icon::Rotate, "##rotate", "Rotate   E"},
                                        {Tool::Scale, Icon::Scale, "##scale", "Scale   R"}}) {
        if (ui::button(icon, id, viewport_.tool == tool)) viewport_.tool = tool;
        ui::hint(hint);
        ImGui::SameLine(0, 3);
    }
    ImGui::SameLine(0, 10);
    // Scaling always happens along an object's own axes.
    const bool local = viewport_.local || viewport_.tool == Tool::Scale;
    ImGui::BeginDisabled(viewport_.tool == Tool::Scale);
    if (ui::button(Icon::Axes, compact ? "##axes" : local ? "Local" : "World", local, false, compact ? 0 : 84))
        viewport_.local = !viewport_.local;
    ImGui::EndDisabled();
    ui::hint(local ? "Handles follow the object   X" : "Handles follow the world   X");
    ImGui::SameLine();
    if (ui::button(Icon::Grid, "##grid", viewport_.grid)) viewport_.grid = !viewport_.grid;
    ui::hint("Show grid   G");
    ImGui::SameLine();
    ImGui::Checkbox("Snap", &viewport_.snap.on);
    ui::hint("Hold Ctrl while dragging to switch snapping   /   Right-click for step sizes");
    if (ImGui::BeginPopupContextItem("##snapSteps")) {
        ImGui::TextDisabled("Snap steps");
        ImGui::SetNextItemWidth(130);
        ImGui::DragFloat("Move", &viewport_.snap.move, .01f, .01f, 100, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(130);
        ImGui::DragFloat("Rotate", &viewport_.snap.rotate, 1, 1, 180, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(130);
        ImGui::DragFloat("Scale", &viewport_.snap.scale, .01f, .01f, 10, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::EndPopup();
    }
    ImGui::SameLine(edge - x - 79);
    if (ui::button(Icon::Focus, "##frame")) frameSelection();
    ui::hint("Frame selection   F");
    ImGui::SameLine();
    if (ui::button(Icon::Reload, "##home")) viewport_.reset(*scene().find(editorCamId_), scene().is2D);
    ui::hint("Reset editor camera   Home");
    ImGui::End();

    // The viewport is not an ImGui window, so it takes drops by hand.
    if (const auto* payload = ImGui::GetDragDropPayload(); payload && payload->IsDataType("vke.asset")) {
        const auto mouse = ImGui::GetIO().MousePos;
        const glm::vec2 at{mouse.x, mouse.y}, end = viewport_.pos + viewport_.size;
        if (glm::all(glm::greaterThan(at, viewport_.pos)) && glm::all(glm::lessThan(at, end))) {
            ImGui::GetBackgroundDrawList()->AddRect({viewport_.pos.x + 2, viewport_.pos.y + 2}, {end.x - 2, end.y - 2},
                                                    ui::violet, 4, 0, 2);
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                dropAsset(static_cast<const char*>(payload->Data), at);
        }
    }
    const auto before = selection_.ids();
    editing_ |= viewport_.draw(renderer(), scene(), *scene().find(editorCamId_), selection_);
    if (selection_.ids() != before) {
        filter_.clear();
        reveal_ = true;
    }

    ui::beginPanel("Inspector", {w - right, top}, {right, end - top});
    drawInspector();
    ImGui::End();

    assetFocus_ = false;
    if (bottom) {
        ui::beginPanel("##dock", {0, end - bottom}, {edge, bottom}, {12, 8});
        const bool narrow = edge < 820;
        if (ui::button(Icon::Folder, narrow ? "##project" : "Project", bottom_ == Bottom::Project)) bottom_ = Bottom::Project;
        ui::hint("Project assets");
        ImGui::SameLine();
        if (ui::button(Icon::Console, narrow ? "##console" : "Console", bottom_ == Bottom::Console)) bottom_ = Bottom::Console;
        ui::hint("Console");
        ImGui::SameLine();
        if (ui::button(Icon::Code, narrow ? "##activity" : "Activity", bottom_ == Bottom::Activity)) bottom_ = Bottom::Activity;
        ui::hint("Agent tasks, notes and locks");
        ImGui::SameLine(edge - 42);
        if (ImGui::Button(" - ", {28, 28})) bottom_ = Bottom::Hidden;
        ui::hint("Hide panel   Ctrl+J");
        if (bottom_ == Bottom::Project) {
            ImGui::SameLine(narrow ? 146 : 348);
            assets_.draw();
            assetFocus_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        } else if (bottom_ == Bottom::Console)
            drawConsole();
        else if (bottom_ == Bottom::Activity)
            drawActivity();
        ImGui::End();
    }
    drawStatus();
    artReview_.draw(project_.dir, *thumbnails_);
    if (artReview_.visible() && renderMode() == RenderMode::OnDemand) requestRedraw();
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
        if (ImGui::MenuItem("Package game", "Ctrl+B", false, !packaging_.valid())) package();
        ui::hint("Create a version for others to play, in the project's build folder");
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) request(Action::Quit);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, history_.canUndo())) restoreEdit(false);
        if (ImGui::MenuItem("Redo", "Ctrl+Shift+Z", false, history_.canRedo())) restoreEdit(true);
        ImGui::Separator();
        if (ImGui::MenuItem("Paste", "Ctrl+V", false, !clipboard_.empty())) paste(clipboard_, "");
        ImGui::BeginDisabled(selection_.empty());
        drawSelectionMenu();
        ImGui::EndDisabled();
        ImGui::Separator();
        if (ImGui::MenuItem("Project settings...")) openSettings_ = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Create")) {
        drawCreateMenu();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Project", nullptr, bottom_ == Bottom::Project)) bottom_ = Bottom::Project;
        if (ImGui::MenuItem("Console", nullptr, bottom_ == Bottom::Console)) bottom_ = Bottom::Console;
        if (ImGui::MenuItem("Activity", nullptr, bottom_ == Bottom::Activity)) bottom_ = Bottom::Activity;
        if (ImGui::MenuItem("Art review...")) artReview_.open();
        if (ImGui::MenuItem("Bottom panel", "Ctrl+J", bottom_ != Bottom::Hidden))
            bottom_ = bottom_ == Bottom::Hidden ? Bottom::Project : Bottom::Hidden;
        ImGui::MenuItem("Stats", nullptr, &showStats_);
        ImGui::MenuItem("Grid", "G", &viewport_.grid);
        if (project_.hasPostProcess && ImGui::MenuItem("Post-process", nullptr, previewFilter_, filterReady_))
            previewFilter(!previewFilter_);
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
        ImGui::TextUnformatted("Q, W, E and R switch between select, move, rotate and scale.");
        ImGui::TextUnformatted("Drag a colored handle for one axis, the center for all.");
        ImGui::TextUnformatted("X switches between world and local handles.");
        ImGui::TextUnformatted("Hold Ctrl to snap. Right-click Snap to set the steps.");
        ImGui::TextUnformatted("Esc cancels a drag.");
        ImGui::Separator();
        ImGui::TextDisabled("Hierarchy");
        ImGui::TextUnformatted("Shift-click or Ctrl-click to select several entities.");
        ImGui::TextUnformatted("Drop an entity on another to make it a child.");
        ImGui::TextUnformatted("Double-click an entity to frame it.");
        ImGui::Separator();
        ImGui::TextDisabled("Inspector");
        ImGui::TextUnformatted("Drag a number or Ctrl-click to type.");
        ImGui::TextUnformatted("Right-click a component header to remove it.");
        ImGui::Separator();
        ImGui::TextDisabled("Project");
        ImGui::TextUnformatted("Right-click an asset to add it to the scene.");
        ImGui::TextUnformatted("Double-click a scene to open it.");
        ImGui::TextUnformatted("F5 starts Play. F6 pauses, F7 advances one step. Esc restores the edit.");
        ImGui::TextUnformatted("Scripts compile when you save them. Click an error to open its line.");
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

void EditorApp::drawCreateMenu(uint32_t parent) {
    bool created = false;
    auto add = [&](const char* name) -> Entity& {
        auto& e = scene().createEntity(name);
        if (Entity* above = scene().find(parent)) {
            scene().setParent(e, above, false);
            collapsed_.erase(above->uuid());
        } else if (scene().is2D)
            e.transform().position = glm::vec3(glm::vec2(scene().find(editorCamId_)->transform().position), 0);
        select(e.id());
        created = true;
        return e;
    };
    if (ImGui::MenuItem("Empty Entity")) add("Entity");
    ImGui::Separator();
    if (scene().is2D) {
        if (ImGui::MenuItem("Sprite")) add("Sprite").add<SpriteComponent>();
        if (ImGui::MenuItem("Light")) add("Light").add<LightComponent>().shadows = true;
        ui::hint("The scene gets dark where no light shines");
    } else {
        for (auto [name, primitive] : {std::pair{"Cube", Primitive::Cube},
                                       {"Sphere", Primitive::Sphere},
                                       {"Plane", Primitive::Plane}}) {
            if (ImGui::MenuItem(name))
                add(name).add<MeshRendererComponent>().mesh = renderer().primitive(primitive);
        }
        if (ImGui::MenuItem("Light")) {
            Entity& light = add("Light");
            if (!parent) light.transform().position.y = 3;
            light.add<LightComponent>();
        }
    }
    if (ImGui::MenuItem("Camera"))
        add("Camera").add<CameraComponent>().primary = scene().primaryCamera() == nullptr;
    if (created) commitEdit();
}

void EditorApp::drawSelectionMenu() {
    auto* active = scene().find(selection_.active());
    if (ImGui::MenuItem("Frame selection", "F")) frameSelection();
    if (ImGui::MenuItem("Rename", "F2")) rename_ = true;
    if (ImGui::MenuItem("Pin a note...")) {
        bottom_ = Bottom::Activity;
        notesTab_ = focusNote_ = true;
        pinPosition_ = false;
    }
    const bool locked = selectedLocked();
    if (ImGui::MenuItem(locked ? "Unlock for agents" : "Lock for agents")) setSelectedLocks(!locked);
    if (ImGui::BeginMenu("Create child", active)) {
        drawCreateMenu(selection_.active());
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Move to top level", nullptr, false, active && active->parent())) reparentSelection(nullptr);
    if (ImGui::MenuItem(active && !active->activeSelf() ? "Switch on" : "Switch off")) switchSelection(active && !active->activeSelf());
    ImGui::Separator();
    if (ImGui::MenuItem("Copy", "Ctrl+C")) copySelection();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D")) duplicateSelection();
    if (ImGui::MenuItem("Delete", "Del")) deleteSelection();
    ImGui::Separator();
    if (ImGui::MenuItem("Create prefab", nullptr, false, active && !editingPrefab())) createPrefab();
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
    if (reveal_)
        if (auto* e = scene().find(selection_.active()))
            for (auto* above = e->parent(); above; above = above->parent()) collapsed_.erase(above->uuid());

    lastRows_ = std::exchange(rows_, {});
    const auto query = lower(filter_);
    // Actions can change the entity list, so they run after the loop.
    for (size_t i = 0; i < scene().entities().size(); ++i) {
        Entity& e = *scene().entities()[i];
        if (e.id() == editorCamId_) continue;
        if (query.empty() ? !e.parent() : lower(e.name).find(query) != std::string::npos)
            drawHierarchyRow(e, 0, query.empty());
    }
    reveal_ = false;
    if (rows_.empty()) ImGui::TextDisabled(query.empty() ? "Use + to add an entity." : "No matching entities");

    // Below the last row: clear the selection or drop to the top level.
    const ImVec2 rest = ImGui::GetContentRegionAvail();
    if (rest.y > 4) {
        if (ImGui::InvisibleButton("##empty", {std::max(rest.x, 1.f), rest.y})) selection_.clear();
        if (ImGui::BeginDragDropTarget()) {
            if (ImGui::AcceptDragDropPayload("vke.entity")) {
                dropped_ = true;
                dropParent_ = 0;
            }
            ImGui::EndDragDropTarget();
        }
    }
    if (ImGui::BeginPopup("##entityActions")) {
        drawSelectionMenu();
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    if (std::exchange(dropped_, false)) reparentSelection(scene().find(dropParent_));
}

void EditorApp::drawHierarchyRow(Entity& e, int depth, bool tree) {
    rows_.push_back(e.id());
    const bool parent = tree && !e.children().empty();
    const bool open = parent && !collapsed_.contains(e.uuid());
    const bool current = selection_.contains(e.id());
    const auto& io = ImGui::GetIO();
    ImGui::PushID(static_cast<int>(e.id()));
    const auto p = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, x = p.x + depth * 15.f + 12;
    ImGui::PushStyleColor(ImGuiCol_Header, ui::selected);
    if (ImGui::Selectable("##entity", current, ImGuiSelectableFlags_AllowDoubleClick, {0, 25})) {
        if (parent && io.MousePos.x < x + 3)
            open ? (void)collapsed_.insert(e.uuid()) : (void)collapsed_.erase(e.uuid());
        else if (io.KeyCtrl)
            selection_.toggle(e.id());
        else if (io.KeyShift && !selection_.empty()) {
            const auto from = std::find(lastRows_.begin(), lastRows_.end(), selection_.active());
            const auto to = std::find(lastRows_.begin(), lastRows_.end(), e.id());
            if (from != lastRows_.end() && to != lastRows_.end())
                for (auto it = from;; it += from < to ? 1 : -1) {
                    selection_.add(*it);
                    if (it == to) break;
                }
        } else
            selection_.set(e.id());
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && io.MousePos.x >= x + 3)
        frameSelection();
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
        const uint32_t id = e.id();
        if (!selection_.contains(id)) selection_.set(id);
        ImGui::SetDragDropPayload("vke.entity", &id, sizeof(id));
        if (selection_.ids().size() > 1) ImGui::Text("%zu entities", selection_.ids().size());
        else ImGui::TextUnformatted(e.name.c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (ImGui::AcceptDragDropPayload("vke.entity")) {
            dropped_ = true;
            dropParent_ = e.id();
        }
        ImGui::EndDragDropTarget();
    }
    const bool context = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    if (reveal_ && e.id() == selection_.active()) ImGui::SetScrollHereY();

    auto* dl = ImGui::GetWindowDrawList();
    if (parent) {
        const ImVec2 c{x - 4, p.y + 12};
        if (open) dl->AddTriangleFilled({c.x - 4, c.y - 2}, {c.x + 4, c.y - 2}, {c.x, c.y + 3}, ui::muted);
        else dl->AddTriangleFilled({c.x - 2, c.y - 4}, {c.x + 3, c.y}, {c.x - 2, c.y + 4}, ui::muted);
    }
    entityIcon(e, {x + 14, p.y + 12});
    const bool scripted = e.has<ScriptComponent>();
    const auto* link = e.get<PrefabLink>();
    dl->PushClipRect({x + 30, p.y}, {p.x + width - (scripted ? 28 : 0), p.y + 25}, true);
    const ImU32 color = !link ? ui::ink : link->base ? ui::blue : ui::coral;
    dl->AddText({x + 30, p.y + 4}, e.active() ? color : (color & 0xffffff) | 0x70000000, // off, itself or above
                e.name.empty() ? "Unnamed" : e.name.c_str());
    dl->PopClipRect();
    if (scripted) ui::icon(Icon::Code, {p.x + width - 12, p.y + 12}, ui::muted);
    ui::hint(e.name.c_str());
    ImGui::PopID();
    if (context) {
        if (!current) selection_.set(e.id());
        ImGui::OpenPopup("##entityActions");
    }
    if (open)
        for (size_t i = 0; i < e.children().size(); ++i) drawHierarchyRow(*e.children()[i], depth + 1, true);
}

void EditorApp::drawInspector() {
    ui::headingRow(Icon::Inspector, "Inspector");
    ImGui::Separator();
    auto* e = scene().find(selection_.active());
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
    if (bool on = e->activeSelf(); ImGui::Checkbox("##active", &on)) switchSelection(on);
    ui::hint(e->active() == e->activeSelf() ? "Active. Switched off, it takes no part in the game, nor does anything below it"
                                            : "Off, because an entity above it is switched off");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    editing_ |=
        ImGui::InputTextWithHint("##name", "Entity name", &e->name, ImGuiInputTextFlags_AutoSelectAll);
    const bool multi = selection_.ids().size() > 1;
    if (multi) ImGui::TextDisabled("%zu selected. Edit shared fields together.", selection_.ids().size());
    if (selectedLocked()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::gold), "Locked for agents");
    ImGui::Spacing();
    if (e->has<PrefabLink>()) {
        drawPrefabFields(*e);
        // Reverting and unpacking replace the entity.
        e = scene().find(selection_.active());
        if (!e || !scene().find(inspected_)) {
            ImGui::PopID();
            ImGui::EndChild();
            return;
        }
    }
    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (e->parent()) ImGui::TextDisabled("Relative to %s", e->parent()->name.c_str());
        auto& t = e->transform();
        const auto before = t;
        const bool flat = scene().is2D;
        editing_ |= vectorRow("Position", t.position, flat ? 2 : 3, .05f);
        if (!flat || !e->has<CameraComponent>() || e->has<SpriteComponent>()) {
            editing_ |= vectorRow("Rotation", t.rotation, flat ? 1 : 3, .5f);
            editing_ |= vectorRow("Scale", t.scale, flat ? 2 : 3, .05f, !flat);
        }
        if (multi && (t.position != before.position || t.rotation != before.rotation || t.scale != before.scale))
            for (auto id : selection_.ids()) {
                auto* other = scene().find(id);
                if (!other || other == e) continue;
                auto& dest = other->transform();
                for (int i = 0; i < 3; ++i) {
                    if (before.position[i] != t.position[i]) dest.position[i] = t.position[i];
                    if (before.rotation[i] != t.rotation[i]) dest.rotation[i] = t.rotation[i];
                    if (before.scale[i] != t.scale[i]) dest.scale[i] = t.scale[i];
                }
            }
    }
    const auto oldScripts = multi ? snapshotScripts(*e, scripts_) : SlotProps{};
    const auto fields = multi ? inspectEntity(*e) : nlohmann::json{};
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6, 6});
    const bool changed = editorGui()->drawComponentFields(*this, *e, 90);
    editing_ |= changed;
    ImGui::PopStyleVar();
    if (multi && changed) {
        const auto newScripts = snapshotScripts(*e, scripts_);
        for (auto id : selection_.ids()) {
            auto* other = scene().find(id);
            if (!other || other == e) continue;
            copyInspectorFields(*e, fields, *other);
            if (oldScripts != newScripts) copyScriptEdits(*other, scripts_, oldScripts, newScripts);
        }
    }
    ImGui::PopID();
    ImGui::EndChild();
}

void EditorApp::drawConsole() {
    if (ImGui::SmallButton("Clear")) console_.clear();
    ImGui::BeginChild("##console_lines", {0, 0}, 0, ImGuiWindowFlags_HorizontalScrollbar);
    for (const Console::Line& line : console_.lines()) {
        using Level = Console::Level;
        ImGui::PushStyleColor(ImGuiCol_Text, line.level == Level::Error     ? ui::coral
                                             : line.level == Level::Warning ? ui::gold
                                             : line.level == Level::Detail  ? ui::muted
                                                                            : ui::ink);
        ImGui::PushID(&line);
        if (line.file.empty())
            ImGui::TextUnformatted(line.text.c_str());
        else {
            if (ImGui::Selectable(line.text.c_str())) openFile_(line.file, line.line);
            ImGui::SetItemTooltip("Open %s at line %d", line.file.filename().c_str(), line.line);
        }
        ImGui::PopID();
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
    ImGui::TextUnformatted(playWhenBuilt_         ? "Starting..."
                           : scripts_.building() ? "Compiling..."
                           : packaging_.valid()  ? "Packaging..."
                           : dirty()             ? "Unsaved changes"
                                                 : "Saved");
    ImGui::SameLine(185);
    if (bottom_ == Bottom::Hidden) {
        if (ImGui::SmallButton("Show panel")) bottom_ = Bottom::Project;
    } else
        ImGui::TextDisabled("%s", scene().is2D
                                      ? "Right drag to pan     Scroll to zoom     Shift-click to add"
                                      : "RMB + WASD / QE to fly     Scroll to dolly     Shift-click to add");
    if (showStats_) {
        ImGui::SameLine(size.x - 263);
        ImGui::TextDisabled("%zu entities     %.0f FPS     %.1f ms", scene().entities().size() - 1,
                            io.Framerate, 1000.f / std::max(io.Framerate, 1.f));
    }
    ImGui::End();
}

void EditorApp::drawPrefabFields(Entity& e) {
    const PrefabLink link = *e.get<PrefabLink>();
    Entity* root = scene().findByUuid(link.instance);
    if (!root) return;
    ImGui::PushID("prefab");
    const auto p = ImGui::GetCursorScreenPos();
    ui::icon(Icon::Prefab, {p.x + 10, p.y + 9}, link.base ? ui::blue : ui::coral);
    ImGui::Dummy({20, 18});
    ImGui::SameLine();
    ImGui::TextWrapped("%s", link.path.c_str());
    if (!link.base) {
        ImGui::TextWrapped("This prefab file is missing. Restore it and reopen the scene. "
                           "Saving keeps the instance as it was.");
    } else {
        if (ImGui::Button("Open")) request(Action::OpenScene, link.path);
        ui::hint("Edit the prefab file");
        ImGui::SameLine();
        if (&e != root) {
            if (ImGui::Button("Select root")) select(root->id());
            ImGui::PopID();
            ImGui::Separator();
            return;
        }
        if (ImGui::Button("Unpack")) {
            serializer().unpack(*root);
            commitEdit();
            ImGui::PopID();
            return;
        }
        ui::hint("Turn this instance into ordinary entities");
        if (!ImGui::IsAnyItemActive()) capture(); // show live script values
        const auto changes = serializer().overrides(*root);
        const auto count = std::count_if(changes.begin(), changes.end(), [](auto& c) { return !c.placement; });
        const bool added = std::any_of(scene().entities().begin(), scene().entities().end(), [&](const auto& child) {
            const auto* own = child->template get<PrefabLink>();
            return child->isDescendantOf(*root) && (!own || own->instance != link.instance);
        });
        ImGui::SameLine();
        ImGui::BeginDisabled(!count && !added);
        if (ImGui::Button("Apply all")) {
            std::string message;
            auto io = serializer();
            if (const auto json = io.apply(*root, message); !json.empty()) {
                acknowledgeFiles({link.path});
                for (const auto& text : io.warnings()) log(text);
                log("Updated " + link.path);
                if (replaceScene(json, selectedUuids())) commitEdit();
            } else
                error("Apply failed: " + message);
        }
        ImGui::EndDisabled();
        ui::hint("Write these overrides and added children to the prefab file");
        const std::string label = std::to_string(count) + (count == 1 ? " override" : " overrides") + "###overrides";
        if (count && ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
            for (size_t i = 0; i < changes.size(); ++i) {
                const auto& change = changes[i];
                if (change.placement) continue;
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::SmallButton("Revert")) {
                    const auto selection = selectedUuids();
                    if (replaceScene(serializer().revert(*root, change), selection)) commitEdit();
                    ImGui::PopID();
                    break;
                }
                ImGui::SameLine();
                std::string field = change.field.empty() ? "removed" : change.field.substr(1);
                std::replace(field.begin(), field.end(), '/', '.');
                ImGui::TextDisabled("%s", change.entity.c_str());
                ImGui::SameLine();
                ImGui::TextUnformatted(field.c_str());
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
    }
    ImGui::PopID();
    ImGui::Separator();
}

void EditorApp::frameSelection() {
    viewport_.frame(*scene().find(editorCamId_), scene(), selection_);
}

void EditorApp::copySelection() {
    if (selection_.empty()) return;
    capture(); // refresh script values
    clipboard_ = serializer().copy(selection_.ids());
}

void EditorApp::paste(const std::string& json, const char* suffix) {
    if (json.empty()) return;
    std::string message;
    const auto created = serializer().paste(json, message);
    if (created.empty()) return error("Paste failed: " + message);
    scripts_.instantiate(scene());
    selection_.clear();
    for (uint32_t id : created) {
        Entity& e = *scene().find(id);
        e.name += suffix;
        // Two primary cameras would make Play depend on their order.
        if (auto* camera = e.get<CameraComponent>()) camera->primary = false;
        e.transform().position.x += .5f;
        selection_.add(id);
    }
    reveal_ = true;
    filter_.clear();
    commitEdit();
}

void EditorApp::duplicateSelection() {
    if (selection_.empty()) return;
    capture();
    paste(serializer().copy(selection_.ids()), " Copy");
}

void EditorApp::deleteSelection() {
    if (selection_.empty()) return;
    renderer().waitIdle();
    for (uint32_t id : std::vector(selection_.ids())) scene().destroyEntity(id);
    selection_.clear();
    commitEdit();
}

void EditorApp::switchSelection(bool on) {
    for (uint32_t id : selection_.ids())
        if (Entity* e = scene().find(id)) e->setActive(on);
    commitEdit();
}

void EditorApp::reparentSelection(Entity* parent) {
    bool changed = false;
    for (Entity* e : selection_.topLevel(scene())) {
        if (const auto* link = e->get<PrefabLink>(); link && link->instance != e->uuid()) {
            log(e->name + " belongs to a prefab instance. Unpack it to change its structure.");
            bottom_ = Bottom::Console;
        } else if (e->parent() != parent) {
            if (!scene().setParent(*e, parent)) log("Cannot move " + e->name + " below itself");
            else changed = true;
        }
    }
    if (!changed) return;
    if (parent) collapsed_.erase(parent->uuid());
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
        if (pressed(ImGuiKey_B)) package();
        if (pressed(ImGuiKey_O)) requestOpenPopup_ = true;
        if (pressed(ImGuiKey_J)) bottom_ = bottom_ == Bottom::Hidden ? Bottom::Project : Bottom::Hidden;
        if (pressed(ImGuiKey_Z)) restoreEdit(io.KeyShift);
        if (pressed(ImGuiKey_Y)) restoreEdit(true);
        if (pressed(ImGuiKey_D) && !assetFocus_) duplicateSelection();
        if (pressed(ImGuiKey_C) && !assetFocus_) copySelection();
        if (pressed(ImGuiKey_V) && !assetFocus_) paste(clipboard_, "");
        if (pressed(ImGuiKey_A) && !assetFocus_) {
            for (const auto& e : scene().entities())
                if (e->id() != editorCamId_) selection_.add(e->id());
        }
    } else {
        if (pressed(ImGuiKey_F5)) enterPlay();
        if (pressed(ImGuiKey_G)) viewport_.grid = !viewport_.grid;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) { // these keys also fly the camera
            if (pressed(ImGuiKey_Q)) viewport_.tool = Tool::Select;
            if (pressed(ImGuiKey_W)) viewport_.tool = Tool::Move;
            if (pressed(ImGuiKey_E)) viewport_.tool = Tool::Rotate;
            if (pressed(ImGuiKey_R)) viewport_.tool = Tool::Scale;
        }
        if (pressed(ImGuiKey_X)) viewport_.local = !viewport_.local;
        if (pressed(ImGuiKey_Home)) viewport_.reset(*scene().find(editorCamId_), scene().is2D);
        if (pressed(ImGuiKey_F)) frameSelection();
        if (pressed(ImGuiKey_F2) && !assetFocus_ && !selection_.empty()) rename_ = true;
        if (pressed(ImGuiKey_Delete) && !assetFocus_) deleteSelection();
    }
}
