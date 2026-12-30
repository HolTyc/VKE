#include "EditorApp.hpp"

#include <vke/File.hpp>
#include <vke/ProjectCheck.hpp>
#include <vke/Schema.hpp>
#include <vke/ScriptSchema.hpp>
#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <set>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
std::string uuidText(uint64_t uuid) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(uuid));
    return text;
}

std::set<std::string> changes(const json& before, const json& after) {
    std::set<std::string> paths;
    for (const auto& [key, value] : before.items())
        if (!after.contains(key) || after.at(key) != value) paths.insert(key);
    for (const auto& [key, value] : after.items())
        if (!before.contains(key)) paths.insert(key);
    return paths;
}
} // namespace

float EditorApp::idlePollSeconds() const {
    // Let on-demand editors sleep between filesystem checks.
    return state_ == State::Edit ? .35f : 0;
}

void EditorApp::beginActivity(std::string text) {
    disk_ = std::move(text);
    conflicts_ = json::array();
    directions_ = activity_ = versions_ = nullptr;
    lastWatchError_.clear();
    noteText_.clear();
    watchProject(0, true);
    publishState();
    if (!scripts_.building()) checkProject();
}

void EditorApp::publishState() {
    if (state_ == State::NoProject) return;
    json selection = json::array();
    if (state_ == State::Edit)
        for (auto id : selection_.ids()) {
            auto* e = scene().find(id);
            if (e) selection.push_back({{"id", uuidText(e->uuid())}, {"name", e->name}});
        }
    else
        for (auto uuid : history_.current().selection) selection.push_back({{"id", uuidText(uuid)}});
    const auto result = session_.publish(project_.dir,
        {{"scene", currentScene_.generic_string()}, {"selection", selection},
         {"unsaved", dirty()}, {"playing", state_ == State::Play}, {"conflicts", conflicts_}});
    if (!result.value("ok", false) && result.value("error", "") != lastWatchError_) {
        lastWatchError_ = result.value("error", "");
        log(lastWatchError_, Console::Level::Warning);
    }
}

void EditorApp::checkProject() {
    if (scripts_.building()) return;
    try {
        const auto diagnostics = vke::checkProject(project_.dir,
            buildFailed_ && !scripts_.loaded() ? json(nullptr) : vke::scriptSchema(scripts_));
        for (const auto& d : diagnostics) {
            std::string where = d.value("file", "");
            if (d.contains("entity") && d["entity"].is_object()) where += " " + d["entity"].value("name", "");
            const auto fix = d.value("suggestion", "");
            log(where + d.value("path", "") + ": " + d.value("message", "") + (fix.empty() ? "" : " (" + fix + ")"),
                d.value("severity", "") == "error" ? Console::Level::Error : Console::Level::Warning);
        }
    } catch (const std::exception& e) {
        log(std::string("Project check failed: ") + e.what(), Console::Level::Warning);
    }
}

void EditorApp::loadShaders() {
    std::string messages;
    if (!buildShaders(project_.dir, messages)) {
        error("Shader compilation failed. Previous shaders are unchanged.\n" + messages);
        return;
    }
    if (!messages.empty()) log(messages, Console::Level::Warning);
    renderer().waitIdle();
    std::vector<std::string> keep;
    // A missing or partially written pair must not reach the driver.
    auto verify = [&](const std::string& path) {
        std::string bytes;
        if (!vke::readFile(renderer().resolvePath(path), bytes) || bytes.size() < 20 || bytes.size() % 4 ||
            !bytes.starts_with("\x03\x02\x23\x07"))
            throw std::runtime_error("Missing or invalid SPIR-V: " + path);
    };
    for (const auto& shader : project_.shaders) {
        if (shader.name.empty()) continue;
        keep.push_back(shader.name);
        try {
            verify(shader.vert);
            verify(shader.frag);
            renderer().registerShader(shader.name, shader.vert, shader.frag);
            log("Registered shader " + shader.name);
        } catch (const std::exception& ex) {
            error("Cannot register shader " + shader.name + ": " + ex.what());
        }
    }
    for (const auto& name : registeredShaders_)
        if (std::find(keep.begin(), keep.end(), name) == keep.end()) renderer().removeShader(name);
    registeredShaders_ = std::move(keep);
    if (project_.hasPostProcess) {
        try {
            verify(project_.postVert);
            verify(project_.postFrag);
            renderer().setPostProcessShader(project_.postVert, project_.postFrag);
            renderer().postProcessStrength = project_.postStrength;
            renderer().postProcessParams = project_.postParams;
        } catch (const std::exception& ex) {
            project_.hasPostProcess = false;
            error(std::string("Post-process disabled: ") + ex.what());
        }
    }
    renderer().setPostProcessEnabled(false);
}

void EditorApp::acknowledgeFiles(const std::vector<fs::path>& files) {
    const auto result = vke::tasks::acknowledge(project_.dir, files);
    if (!result.value("ok", false)) log(result.value("error", ""), Console::Level::Warning);
}

bool EditorApp::syncScene() {
    try {
        std::string text, message;
        if (!vke::readFile(project_.dir / currentScene_, text))
            throw std::runtime_error("The file is missing or unreadable. Restore it before saving.");
        if (text == disk_) return true;
        if (editing_) commitEdit();

        // Disk files may omit defaults and version 1 ids. Compare normalized
        // values, so that a newly explicit default does not conflict with a
        // user's unsaved change to a different property.
        vke::Scene incoming;
        incoming.is2D = scene().is2D;
        vke::SceneSerializer reader(incoming, project_.dir);
        reader.completeScript = [this](vke::ScriptSlot& slot) { scripts_.completeProps(slot); };
        if (!reader.deserialize(text, message)) throw std::runtime_error(message);
        incoming.forEach<vke::ScriptComponent>([this](auto&, auto& component) {
            for (auto& slot : component.slots) scripts_.completeProps(slot);
        });
        const auto canonical = reader.serialize();
        const auto base = json::parse(history_.saved());
        const auto remote = json::parse(canonical);
        const auto locked = vke::tasks::locks(project_.dir, currentScene_);
        const auto& current = history_.current().json;
        const auto result = vke::tasks::merge(base, json::parse(current), remote, locked);
        const auto next = vke::formatScene(result.document);
        if (!replaceScene(next, selectedUuids())) return false;
        // Apply the same remote edits independently to all local undo and redo
        // entries. Ctrl+Z can still undo a gesture without undoing an agent.
        const auto snapshot = capture();
        history_.rebase(canonical, [&](const std::string& entry) {
            if (entry == current) return snapshot;
            return vke::formatScene(vke::tasks::merge(base, json::parse(entry), remote, locked).document);
        });
        disk_ = std::move(text);
        if (!result.conflicts.empty()) {
            for (auto detail : result.conflicts) {
                detail["file"] = currentScene_.generic_string();
                log("Conflict in " + currentScene_.string() + " " + detail.value("id", "") +
                    detail.value("path", "") + ". Kept your version.", Console::Level::Warning);
                conflicts_.push_back(std::move(detail));
            }
            bottom_ = Bottom::Activity;
        } else log("Updated " + currentScene_.generic_string() + " from disk");
        saveRecovery();
        publishState();
        return true;
    } catch (const std::exception& ex) {
        error("Cannot update " + currentScene_.string() + ": " + ex.what());
        return false;
    }
}

void EditorApp::watchProject(float dt, bool force) {
    if (state_ != State::Edit) return;
    if (!force) {
        if ((projectWatchIn_ -= dt) > 0) return;
        // Never invalidate a widget's edit buffer or a live transform drag.
        if (editing_ || viewport_.dragging() || ImGui::IsAnyItemActive() || !recovered_.empty()) return;
    }
    projectWatchIn_ = renderMode() == vke::RenderMode::OnDemand ? .1f : .45f;
    const auto observed = vke::tasks::observe(project_.dir);
    if (!observed.value("ok", false)) {
        const auto problem = observed.value("error", "");
        if (lastWatchError_ != problem) log(problem, Console::Level::Warning);
        lastWatchError_ = problem;
        return;
    }
    lastWatchError_.clear();
    directions_ = vke::tasks::status(project_.dir);
    activity_ = vke::tasks::list(project_.dir);
    const auto& now = observed.at("versions");
    const auto changed = versions_.is_null() ? std::set<std::string>{} : changes(versions_, now);
    versions_ = now;
    if (changed.empty() && !force) return;

    std::vector<std::string> assets;
    bool prefabs = false, settings = false, shaders = false, sounds = false;
    for (const auto& path : changed) {
        const auto ext = fs::path(path).extension();
        const auto kind = vke::assetKind(path);
        if (kind == vke::AssetKind::Image || kind == vke::AssetKind::Model) assets.push_back(path);
        if (kind == vke::AssetKind::Audio) sounds = true;
        if (kind == vke::AssetKind::Prefab) prefabs = true;
        if (path == "project.json") settings = true;
        if (ext == ".spv" || ext == ".vert" || ext == ".frag" || ext == ".glsl") shaders = true;
    }
    try {
        bool dimension = false;
        if (settings) {
            Project updated;
            std::string message;
            if (Project::load(project_.dir, updated, message)) {
                dimension = scene().is2D != updated.is2D;
                if (dimension || project_.name != updated.name)
                    assets_.open(updated.dir, updated.name, updated.is2D);
                project_ = std::move(updated);
                scene().is2D = project_.is2D;
                log("Updated project settings from disk");
            } else error("Cannot reload project settings: " + message);
        }
        if (settings || shaders) loadShaders();
        if (!assets.empty()) renderer().invalidateAssets(assets);
        if (sounds) audio().invalidateAssets(scene());
        if (force || changed.contains(currentScene_.generic_string())) syncScene();
        if (dimension || !assets.empty() || (prefabs && hasPrefabs())) {
            // Scene files contain overrides, not a second copy of prefab data.
            // Rebuilding those instances keeps the local overrides intact.
            const auto before = history_.current().json;
            if (replaceScene(before, selectedUuids())) {
                if (dimension) viewport_.reset(*scene().find(editorCamId_), scene().is2D);
                log("Reloaded project assets");
            }
        }
        if (!changed.empty()) checkProject();
    } catch (const std::exception& e) {
        error(std::string("Cannot reload project: ") + e.what());
    }
}

bool EditorApp::selectedLocked() {
    if (!directions_.contains("locks")) return false;
    for (const auto& lock : directions_.at("locks")) {
        if (lock.at("scene") != currentScene_.generic_string()) continue;
        for (auto id : selection_.ids()) {
            const auto* e = scene().find(id);
            if (!e) continue;
            const auto* link = e->get<vke::PrefabLink>();
            if (lock.at("id") == uuidText(link ? link->instance : e->uuid())) return true;
        }
    }
    return false;
}

void EditorApp::setSelectedLocks(bool locked) {
    for (auto id : selection_.ids()) {
        auto* e = scene().find(id);
        if (!e) continue;
        if (const auto* link = e->get<vke::PrefabLink>(); link && link->instance != e->uuid()) {
            e = scene().findByUuid(link->instance);
            if (!e) continue;
            log("The lock covers the whole prefab instance.");
        }
        const auto result = vke::tasks::setLock(project_.dir, currentScene_, uuidText(e->uuid()), locked);
        if (!result.value("ok", false)) error(result.value("error", ""));
    }
    directions_ = vke::tasks::status(project_.dir);
}
