#include "EditorApp.hpp"
#include "EditorStyle.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <utility>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
uint64_t uuidOf(const std::string& id) {
    uint64_t value = 0;
    const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), value, 16);
    return error == std::errc{} && end == id.data() + id.size() ? value : 0;
}

std::string valueOf(const json& conflict, const char* key) {
    if (!conflict.contains(key)) return "(deleted)";
    auto text = conflict.at(key).dump();
    if (text.size() > 96) text = text.substr(0, 93) + "...";
    return text;
}

// "/transform/position/1" -> "transform position Y"
std::string fieldOf(const std::string& path) {
    std::string out;
    std::string_view parent;
    for (size_t at = 0; at < path.size();) {
        const auto end = std::min(path.find('/', at + 1), path.size());
        const auto part = std::string_view(path).substr(at + 1, end - at - 1);
        const bool axis = parent == "position" || parent == "rotation" || parent == "scale" || parent == "velocity";
        if (!out.empty()) out += ' ';
        if (axis && part.size() == 1 && part[0] >= '0' && part[0] <= '2') out += char('X' + part[0] - '0');
        else out += part;
        parent = part;
        at = end;
    }
    return out;
}

std::string ago(int64_t milliseconds) {
    using namespace std::chrono;
    const auto seconds = (duration_cast<std::chrono::milliseconds>(system_clock::now().time_since_epoch()).count() - milliseconds) / 1000;
    if (seconds < 60) return "just now";
    if (seconds < 3600) return std::to_string(seconds / 60) + " min ago";
    if (seconds < 86400) return std::to_string(seconds / 3600) + " h ago";
    return std::to_string(seconds / 86400) + (seconds < 172800 ? " day ago" : " days ago");
}

std::string amount(size_t count, const char* one, const char* many) {
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

bool tab(const char* label, bool active) {
    ImGui::PushStyleColor(ImGuiCol_Button, active ? ui::selected : ui::field);
    ImGui::PushStyleColor(ImGuiCol_Text, active ? ui::violet : ui::ink);
    const bool clicked = ImGui::SmallButton(label);
    ImGui::PopStyleColor(2);
    return clicked;
}

std::string labelOf(const json& change) {
    return change.value("name", change.value("id", ""));
}
} // namespace

void EditorApp::showEntities(const json& items) {
    if (items.empty()) return;
    const auto file = currentScene_.generic_string();
    std::vector<uint32_t> ids;
    std::string other;
    for (const auto& item : items) {
        const auto target = item.value("file", file);
        if (target != file) {
            if (other.empty()) other = target;
            continue;
        }
        if (auto* e = scene().findByUuid(uuidOf(item.value("id", "")))) ids.push_back(e->id());
    }
    if (ids.empty()) {
        if (other.empty()) {
            log("These entities are no longer in the scene.", Console::Level::Warning);
            return;
        }
        request(Action::OpenScene, other);
        showAfterOpen_ = json::array();
        for (const auto& item : items)
            if (item.value("file", "") == other) showAfterOpen_.push_back(item);
        return;
    }
    selection_.clear();
    for (auto id : ids) selection_.add(id);
    filter_.clear();
    reveal_ = true;
    frameSelection();
}

void EditorApp::drawActivity() {
    ImGui::Separator();
    if (!conflicts_.empty()) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::gold), "%zu conflict%s", conflicts_.size(),
                           conflicts_.size() == 1 ? "" : "s");
        ImGui::SameLine();
        const bool keep = ImGui::SmallButton("Keep my edits");
        ui::hint("Keep your version of disputed fields and all independent changes. Save to publish it.");
        ImGui::SameLine();
        const bool disk = ImGui::SmallButton("Reload disk");
        ui::hint("Reopen the whole scene from disk. Ctrl+Z restores your edits.");
        ImGui::BeginChild("##disputes");
        for (const auto& change : conflicts_) {
            ImGui::PushID(&change);
            if (ImGui::SmallButton("Show")) showEntities(json::array({change}));
            ImGui::SameLine();
            const auto id = change.value("id", "");
            const auto* e = scene().findByUuid(uuidOf(id));
            ImGui::TextWrapped("%s   %s   (%s)", e ? e->name.c_str() : id.c_str(),
                               fieldOf(change.value("path", "")).c_str(), change.value("reason", "").c_str());
            ImGui::TextDisabled("Mine");
            ImGui::SameLine();
            ImGui::TextWrapped("%s", valueOf(change, "current").c_str());
            ImGui::SameLine(0, 24);
            ImGui::TextDisabled("Disk");
            ImGui::SameLine();
            ImGui::TextWrapped("%s", valueOf(change, "incoming").c_str());
            ImGui::PopID();
        }
        ImGui::EndChild();
        if (keep || (disk && replaceScene(history_.saved(), selectedUuids()))) {
            if (disk) {
                commitEdit();
                history_.markSaved();
                saveRecovery();
            }
            conflicts_ = json::array();
            errorMessage_.clear();
            publishState();
        }
        return;
    }

    if (tab("Changes", !notesTab_)) notesTab_ = false;
    ImGui::SameLine();
    if (tab("Notes and locks", notesTab_)) notesTab_ = true;
    ImGui::SameLine();
    ImGui::TextDisabled("%s", currentScene_.filename().c_str());

    if (notesTab_) {
        auto* active = scene().find(selection_.active());
        const bool locked = selectedLocked();
        if (active) {
            if (ImGui::Button(locked ? "Unlock for agents" : "Lock for agents")) setSelectedLocks(!locked);
            ImGui::SameLine();
            ImGui::Checkbox("At view center", &pinPosition_);
            ImGui::SameLine();
        }
        const bool center = !active || pinPosition_;
        const auto where = center ? std::string("At view center") : active->name;
        ImGui::SetNextItemWidth(std::max(80.f, ImGui::GetContentRegionAvail().x - 96));
        if (std::exchange(focusNote_, false)) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputTextWithHint("##note", ("Note  /  " + where).c_str(), &noteText_,
                                                      ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        auto* camera = scene().find(editorCamId_);
        if ((ImGui::Button("Pin note") || enter) && !noteText_.empty()) {
            json position = nullptr;
            char id[17]{};
            if (center) {
                const auto p = viewport_.dropPoint(scene(), *camera, viewport_.pos + viewport_.size * .5f);
                position = {p.x, p.y, p.z};
            } else std::snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(active->uuid()));
            const auto response = vke::tasks::note(project_.dir, currentScene_, id, noteText_, position);
            if (!response.value("ok", false)) error(response.value("error", ""));
            else {
                noteText_.clear();
                directions_ = vke::tasks::status(project_.dir);
            }
        }
        ImGui::BeginChild("##directions");
        std::string remove;
        int n = 0;
        if (directions_.contains("notes")) {
            for (const auto& note : directions_.at("notes")) {
                if (note.value("scene", "") != currentScene_.generic_string()) continue;
                ImGui::PushID(&note);
                ++n;
                auto* e = scene().findByUuid(uuidOf(note.value("entity", "")));
                const bool location = note.contains("position") && note["position"].is_array() && note["position"].size() == 3;
                glm::vec3 at{};
                if (e) at = e->worldPosition();
                else if (location) {
                    const auto& p = note["position"];
                    at = {p[0].get<float>(), p[1].get<float>(), p[2].get<float>()};
                }
                if (location || e) viewport_.pin(*camera, scene().is2D, at, n);
                ImGui::BeginDisabled(!location && !e);
                if (ImGui::SmallButton("Show")) {
                    if (e) {
                        select(e->id());
                        frameSelection();
                    } else {
                        auto& view = camera->transform();
                        view.position = scene().is2D ? glm::vec3(glm::vec2(at), 0) : at - view.forward() * 5.f;
                    }
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::SmallButton("Resolve")) remove = note["id"].get<std::string>();
                ImGui::SameLine();
                ImGui::TextWrapped("%d   %s   %s", n, e ? e->name.c_str() : location ? "Location" : "Missing entity",
                                   note.value("text", "").c_str());
                ImGui::PopID();
            }
        }
        if (!remove.empty()) {
            auto result = vke::tasks::removeNote(project_.dir, remove);
            if (!result.value("ok", false)) error(result.value("error", ""));
            directions_ = vke::tasks::status(project_.dir);
        }
        if (n == 0) ImGui::TextDisabled("Pin a note to the selected entity or the center of the view.");
        ImGui::EndChild();
        return;
    }

    ImGui::BeginChild("##tasks");
    std::string undo;
    auto row = [&](const json& task, bool open) {
        const bool undone = task.value("undone", false);
        const auto& entities = task.at("entities");
        const auto& files = task.at("files");
        ImGui::PushID(task.at("id").get_ref<const std::string&>().c_str());
        ImGui::BeginDisabled(entities.empty());
        if (ImGui::SmallButton("Show")) showEntities(entities);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(open || undone || files.empty());
        if (ImGui::SmallButton("Undo")) ImGui::OpenPopup("Undo task");
        ImGui::EndDisabled();
        if (ImGui::BeginPopup("Undo task")) {
            ImGui::TextUnformatted(task.at("title").get_ref<const std::string&>().c_str());
            ImGui::Text("Undo edits to %zu file%s on disk?", files.size(), files.size() == 1 ? "" : "s");
            if (!task.at("nonRestorable").empty())
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::gold), "Files over 16 MiB will be kept.");
            if (ImGui::Button("Undo task")) {
                undo = task.at("id").get<std::string>();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        const std::string when = open ? "in progress" : undone ? "undone" : ago(task.value("timestamp", int64_t{0}));
        if (ImGui::TreeNodeEx("##details", ImGuiTreeNodeFlags_SpanAvailWidth, "%s    %s, %s, %s",
                              task.at("title").get_ref<const std::string&>().c_str(), when.c_str(),
                              amount(files.size(), "file", "files").c_str(),
                              amount(entities.size(), "entity", "entities").c_str())) {
            for (const auto& file : files) {
                const auto& large = task.at("nonRestorable");
                const bool skipped = std::find(large.begin(), large.end(), file) != large.end();
                ImGui::TextWrapped("%s%s", file.get_ref<const std::string&>().c_str(), skipped ? "   (too large to restore)" : "");
            }
            for (const auto& item : entities) {
                if (item.value("locked", false)) {
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::coral), "Locked");
                    ImGui::SameLine();
                }
                ImGui::PushID(&item);
                if (ImGui::SmallButton("Frame")) showEntities(json::array({item}));
                ImGui::SameLine();
                ImGui::TextWrapped("%s   %s", labelOf(item).c_str(), item.value("file", "").c_str());
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    };
    if (activity_.value("ok", false)) {
        if (activity_.at("active").is_object()) row(activity_.at("active"), true);
        for (const auto& copy : activity_.at("copies")) row(copy, true);
        const auto& tasks = activity_.at("tasks");
        for (auto it = tasks.rbegin(); it != tasks.rend(); ++it) row(*it, false);
        if (tasks.empty() && activity_.at("active").is_null() && activity_.at("copies").empty()) {
            ImGui::TextWrapped("Changes by AI agents and other programs appear here, and you can undo them.");
            ImGui::TextDisabled("Start an agent such as Claude Code or Codex in the project folder. It reads AGENTS.md there.");
            if (ImGui::SmallButton("Copy folder")) ImGui::SetClipboardText(project_.dir.c_str());
        }
    } else ImGui::TextDisabled("History is unavailable.");
    ImGui::EndChild();
    if (!undo.empty()) {
        auto result = vke::tasks::undo(project_.dir, undo);
        if (result.value("ok", false)) {
            log("Undid task " + result["task"].value("title", ""));
            watchProject(0, true);
        } else {
            error(result.value("error", ""));
            if (result.contains("conflicts"))
                for (const auto& item : result["conflicts"]) log(item.dump(), Console::Level::Warning);
        }
    }
}
