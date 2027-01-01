#include "EditorApp.hpp"
#include "EditorStyle.hpp"
#include "Recovery.hpp"

#include <vke/Keys.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/Script.hpp>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <utility>

namespace fs = std::filesystem;

void EditorApp::onStart() {
    // Use the shared ImGui backend and component fields, with our own layout.
    setEditorVisible(false);
    editorGui()->setScriptHost(&scripts_);
    ui::initStyle();
    auto* handle = window().handle();
    glfwSetWindowSizeLimits(handle, 940, 620, GLFW_DONT_CARE, GLFW_DONT_CARE);
    if (auto* monitor = glfwGetPrimaryMonitor()) {
        int x, y, w, h;
        glfwGetMonitorWorkarea(monitor, &x, &y, &w, &h);
        if (w < 1600 || h < 960) glfwSetWindowSize(handle, std::min(w, 1600), std::clamp(h - 60, 620, 900));
    }
    browser_.reset();
    loadRecentProjects();
    templates_ = Project::listTemplates(VKE_EDITOR_TEMPLATE_DIR);
    if (templates_.empty()) error(std::string("No templates in ") + VKE_EDITOR_TEMPLATE_DIR);

    assets_.onOpenScene = [this](const fs::path& rel) { request(Action::OpenScene, rel); };
    thumbnails_ = std::make_unique<Thumbnails>(renderer().context());
    assets_.thumbnail = [this](const fs::path& file) { return thumbnails_->get(file); };
    assets_.usersOf = [this](const fs::path& rel) { return usersOf(rel); };
    editorGui()->preview = [this](const std::string& path) { return thumbnails_->get(renderer().resolvePath(path)); };
    editorGui()->listAssets = [this](vke::AssetKind kind) { return vke::listAssets(project_.dir, kind); };
    assets_.onAddAsset = [this](const fs::path& rel) { addAsset(rel, nullptr); };
    assets_.onFileRenamed = [this](const fs::path& from, const fs::path& to) { renameAsset(from, to); };
    assets_.onScriptsChanged = [this] { reloadScripts(); };
    assets_.onLog = [this](const std::string& text) { log(text); };

    vke::setTraceSink([this](std::string_view kind, std::string_view message, const vke::Entity*, const vke::Entity*) {
        if (kind == "error") error(std::string(message));
        else if (kind == "warning") log(std::string(message), Console::Level::Warning);
        else if (kind == "log") log(std::string(message));
    });
    if (!startupProject_.empty()) openProject(startupProject_);
}

void EditorApp::close() {
    if (state_ == State::Play) stopRequested_ = true; // a script is still running
    else Application::close();
}

void EditorApp::onUpdate(float dt) {
    if (window().shouldClose() && dirty()) {
        glfwSetWindowShouldClose(window().handle(), GLFW_FALSE);
        if (state_ == State::Play) stopPlay();
        request(Action::Quit);
    }
    if (state_ == State::Play) {
        if (!playPaused_) {
            runtime_.update(dt);
            renderer().postProcessTime += dt;
        } else if (std::exchange(stepOnce_, false)) {
            constexpr float step = vke::GameRuntime::fixedStep;
            advanceAnimations(gameTime().of(step));
            runtime_.update(step);
            renderer().postProcessTime += step;
        }
        if (std::exchange(stopRequested_, false) || window().keyDown(vke::Key::Escape)) stopPlay();
    } else if (state_ == State::Edit) {
        watchProject(dt);
        if (filterReady_ && previewFilter_) {
            previewTime_ += dt;
            renderer().postProcessTime = previewTime_;
        }
        editorGui()->processInput(*this, dt);
        if (recoveryIn_ > 0 && (recoveryIn_ -= dt) <= 0) saveRecovery();
        watchScripts(dt);
    }
}

void EditorApp::onGui() {
    if (state_ == State::NoProject) {
        drawNoProjectWindow();
    } else if (state_ == State::Play) {
        drawPlayControls();
    } else {
        drawWorkspace();
        if (editing_ && !ImGui::IsAnyItemActive() && !viewport_.dragging()) commitEdit();
    }
    // Defer switches until all panels are done using their entity references.
    if (state_ == State::Edit && !viewport_.dragging()) finishBuild();
    finishPackage();
    if (scripts_.building() || packaging_.valid()) requestRedraw(); // notice the end when idle
    drawProjectDialogs();
    if (pending_ != Action::None && !dirty()) proceed();
    publishState();
}

void EditorApp::setPlayPaused(bool paused) {
    if (paused == playPaused_) return;
    playPaused_ = paused;
    stepOnce_ = false;
    setPaused(paused);
    // Hand the mouse back while paused.
    if (paused) resumeCapture_ = window().cursorCaptured();
    if (resumeCapture_) window().setCursorCaptured(!paused);
}

void EditorApp::drawPlayControls() {
    ui::beginPanel("##playing", {ImGui::GetIO().DisplaySize.x / 2 - 115, 12}, {230, 42}, {6, 6});
    const bool stop = ui::button(ui::Icon::Stop, "Stop", true);
    ui::hint("Stop   Esc");
    ImGui::SameLine();
    if (ui::button(playPaused_ ? ui::Icon::Play : ui::Icon::Pause, "##pause", playPaused_)) setPlayPaused(!playPaused_);
    ui::hint(playPaused_ ? "Continue   F6" : "Pause   F6");
    ImGui::SameLine();
    const bool step = ui::button(ui::Icon::Step, "##step");
    ui::hint("Advance one step of 1/60 s   F7");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", playPaused_ ? "Paused" : "Esc");
    ImGui::End();
    if (ImGui::IsKeyPressed(ImGuiKey_F6, false)) setPlayPaused(!playPaused_);
    if (step || ImGui::IsKeyPressed(ImGuiKey_F7)) {
        setPlayPaused(true);
        stepOnce_ = true;
    }
    if (stop) stopPlay();
}

void EditorApp::onSceneRendered() {
    if (state_ == State::Edit && !scene().is2D && viewport_.size.y > 0)
        if (auto* camera = scene().find(editorCamId_))
            viewport_.drawGrid(renderer(), *camera, false);
}

void EditorApp::request(Action action, fs::path path) {
    showAfterOpen_ = nullptr;
    pending_ = action;
    pendingPath_ = std::move(path);
    confirm_ = dirty();
    errorMessage_.clear();
}

void EditorApp::proceed() {
    switch (std::exchange(pending_, Action::None)) {
    case Action::NewProject:
        newProject(pendingPath_, newProjectName_, templates_[templateIdx_].dir);
        break;
    case Action::OpenProject:
        openProject(pendingPath_);
        break;
    case Action::OpenScene:
        openScene(pendingPath_);
        break;
    case Action::Quit:
        Application::close();
        break;
    case Action::None:
        break;
    }
}

void EditorApp::log(const std::string& text, Console::Level level) {
    console_.add(text, level);
    consoleToBottom_ = true;
}

void EditorApp::error(const std::string& text) {
    log(text, Console::Level::Error);
    errorMessage_ = text;
    bottom_ = Bottom::Console;
}

// ------------------------------------------------------------------ projects

void EditorApp::newProject(const fs::path& dir, const std::string& name, const fs::path& templateDir) {
    std::string message;
    const auto projectDir = dir / name;
    if (!Project::scaffold(projectDir, name, templateDir, message))
        return error("New project failed: " + message);
    openProject(projectDir);
}

void EditorApp::openProject(const fs::path& dir) {
    Project loaded;
    std::string message, incoming;
    vke::Scene next = scene().successor();
    std::vector<std::string> warnings;
    // Keep the current project intact until the incoming scene can be read.
    const std::string oldRoot = renderer().assetRoot();
    try {
        if (!Project::load(fs::absolute(dir).lexically_normal(), loaded, message))
            return error("Open project failed: " + message);
        if (!vke::readFile(loaded.dir / loaded.mainScene, incoming))
            return error("Cannot open " + loaded.mainScene);
        renderer().invalidateAssets();
        renderer().setAssetRoot(loaded.dir.string());
        next.is2D = loaded.is2D;
        vke::SceneSerializer reader(next, renderer());
        if (!reader.deserialize(incoming, message)) {
            renderer().setAssetRoot(oldRoot);
            return error("Scene load failed: " + message);
        }
        warnings = reader.warnings();
    } catch (const std::exception& ex) {
        renderer().setAssetRoot(oldRoot);
        return error(std::string("Open project failed: ") + ex.what());
    }

    renderer().waitIdle();
    audio().invalidateAssets(scene());
    scripts_.unload(scene());
    scene() = std::move(next);
    renderer().setPostProcessEnabled(false);
    filterReady_ = previewFilter_ = false;
    previewTime_ = 0;
    project_ = std::move(loaded);
    bottom_ = Bottom::Project;
    errorMessage_.clear();
    console_.clear();
    for (const auto& name : registeredShaders_) renderer().removeShader(name);
    registeredShaders_.clear();
    loadShaders();
    scripts_.setProjectDir(project_.dir);
    playWhenBuilt_ = buildFailed_ = false;
    reloadScripts();
    currentScene_ = project_.mainScene;
    assets_.open(project_.dir, project_.name, project_.is2D);
    beginEditing();
    beginActivity(std::move(incoming));
    viewport_.reset(*scene().find(editorCamId_), scene().is2D);
    rememberProject();
    log("Opened project " + project_.name + " (" + project_.dir.string() + ")");
    for (const auto& text : warnings) log(text);
    for (const auto& [file, path] : vke::missingAssets(project_.dir, [this](auto& p) { return assetExists(p); }))
        if (file != currentScene_) log(file.generic_string() + ": missing file " + path);
    for (const auto& path : recovery::scenes(project_.dir))
        if (path != currentScene_) log("Unsaved changes were kept for " + path.generic_string() + ". Open it to recover them.");
    offerRecovery();
}

void EditorApp::openScene(const fs::path& relPath) {
    if (state_ != State::Edit) return;
    vke::Scene next = scene().successor();
    std::string message, incoming;
    vke::SceneSerializer reader(next, renderer());
    if (!vke::readFile(project_.dir / relPath, incoming)) return error("Cannot open " + relPath.string());
    if (!reader.deserialize(incoming, message)) return error("Scene load failed: " + message);
    rememberView();
    scene() = std::move(next);
    currentScene_ = relPath;
    beginEditing();
    beginActivity(std::move(incoming));
    log("Opened " + relPath.generic_string());
    for (const auto& text : reader.warnings()) log(text);
    offerRecovery();
    if (!showAfterOpen_.empty()) showEntities(std::exchange(showAfterOpen_, nullptr));
}

void EditorApp::beginEditing() {
    state_ = State::Edit;
    editing_ = false;
    recoveryIn_ = 0;
    inspected_ = 0;
    filter_.clear();
    collapsed_.clear();
    viewport_.cancelDrag();
    // Scripts were not loaded yet when the scene was read.
    if (std::string message; hasPrefabs()) serializer().deserialize(serializer().serialize(), message);
    createEditorCamera();
    scripts_.instantiate(scene());
    // Start with something worth editing, preferably scripted.
    selection_.clear();
    for (const auto& e : scene().entities()) {
        if (!(scene().is2D ? e->has<vke::SpriteComponent>() : e->has<vke::MeshRendererComponent>())) continue;
        if (selection_.empty() || e->has<vke::ScriptComponent>()) selection_.set(e->id());
        if (e->has<vke::ScriptComponent>()) break;
    }
    history_.reset({capture(), selectedUuids()});
}

// -------------------------------------------------------------------- assets

bool EditorApp::assetExists(const std::string& path) {
    std::error_code ec;
    return fs::exists(renderer().resolvePath(path), ec);
}

void EditorApp::addAsset(const fs::path& relPath, const glm::vec3* position) {
    if (state_ != State::Edit) return;
    const auto path = relPath.generic_string();
    const auto kind = vke::assetKind(relPath);
    vke::Entity* e = nullptr;
    glm::vec3 at = position ? *position : glm::vec3(0);
    if (scene().is2D && !position) at = glm::vec3(glm::vec2(scene().find(editorCamId_)->transform().position), 0);
    try {
        if (kind == vke::AssetKind::Prefab) {
            const uint32_t id = instantiatePrefab(relPath);
            if (!(e = scene().find(id))) return;
        } else if (scene().is2D && kind == vke::AssetKind::Image) {
            auto texture = renderer().loadTexture(path);
            e = &scene().createEntity(relPath.stem().string());
            e->transform().scale.x = static_cast<float>(texture->width()) / texture->height();
            auto& sprite = e->add<vke::SpriteComponent>();
            sprite.texturePath = path;
            sprite.texture = std::move(texture);
        } else if (!scene().is2D && kind == vke::AssetKind::Model) {
            std::shared_ptr<vke::SkinnedModel> model;
            if (vke::SkinnedModel::isRigged(renderer().resolvePath(path))) try {
                model = renderer().loadSkinnedModel(path);
            } catch (const std::exception& ex) {
                log(std::string(ex.what()) + ". Added without animation.");
            }
            auto mesh = model ? nullptr : renderer().loadModel(path);
            e = &scene().createEntity(relPath.stem().string());
            const float bottom = model ? model->boundsMin().y : mesh->boundsMin().y;
            if (position) at.y -= bottom; // stand on the surface instead of sinking in
            if (model) {
                auto& animated = e->add<vke::SkinnedMeshRendererComponent>();
                animated.material.shader = "skinned";
                animated.modelPath = path;
                const auto& clips = model->clips();
                for (int i = 0; i < static_cast<int>(clips.size()); ++i)
                    if (clips[i].name == "Idle" || clips[i].name == "idle") animated.clip = i;
                animated.model = std::move(model);
            } else {
                auto& drawn = e->add<vke::MeshRendererComponent>();
                drawn.meshSource = mesh->source; // for a mesh collider
                drawn.mesh = std::move(mesh);
            }
        } else if (kind == vke::AssetKind::Audio) {
            e = &scene().createEntity(relPath.stem().string());
            auto& source = e->add<vke::AudioSourceComponent>();
            source.clip = path;
            source.spatial = position && !scene().is2D;
        } else
            return error("Add failed: " + relPath.filename().string() + " cannot be used in a " +
                         (scene().is2D ? "2D" : "3D") + " scene");
    } catch (const std::exception& ex) {
        return error(std::string("Asset load failed: ") + ex.what());
    }
    e->transform().position = at;
    select(e->id());
    commitEdit();
    log("Added " + path + " to the scene");
}

void EditorApp::dropAsset(const fs::path& relPath, glm::vec2 screen) {
    auto& camera = *scene().find(editorCamId_);
    if (vke::assetKind(relPath) != vke::AssetKind::Image || scene().is2D) {
        const glm::vec3 at = viewport_.dropPoint(scene(), camera, screen);
        return addAsset(relPath, &at);
    }
    // In 3D an image becomes the texture of whatever it is dropped on.
    auto* e = scene().find(viewport_.pick(scene(), camera, screen));
    vke::Material* material = nullptr;
    if (e && e->has<vke::MeshRendererComponent>()) material = &e->get<vke::MeshRendererComponent>()->material;
    else if (e && e->has<vke::SkinnedMeshRendererComponent>())
        material = &e->get<vke::SkinnedMeshRendererComponent>()->material;
    if (!material) return log("Drop an image on an object to use it as a texture");
    try {
        material->texture = renderer().loadTexture(relPath.generic_string());
    } catch (const std::exception& ex) {
        return error(std::string("Asset load failed: ") + ex.what());
    }
    material->texturePath = relPath.generic_string();
    select(e->id());
    commitEdit();
}

std::vector<fs::path> EditorApp::usersOf(const fs::path& relPath) {
    auto users = vke::filesUsing(project_.dir, relPath);
    // The open scene may use it without having been saved yet.
    const fs::path nowhere = "-";
    if (std::find(users.begin(), users.end(), currentScene_) == users.end() && currentScene_ != relPath &&
        vke::renameReferences(history_.current().json, relPath, nowhere) != history_.current().json)
        users.push_back(currentScene_);
    return users;
}

void EditorApp::renameAsset(const fs::path& from, const fs::path& to) {
    if (editing_) commitEdit();
    auto document = [&](const std::string& json) { return vke::renameReferences(json, from, to); };
    auto path = [&](const fs::path& old) {
        const auto rel = old.lexically_relative(from);
        if (rel == ".") return to;
        return rel.empty() || rel.begin()->string() == ".." ? old : to / rel;
    };
    std::vector<std::string> problems;
    auto changed = vke::renameProjectReferences(project_.dir, from, to, problems);
    for (const auto& scene : recovery::scenes(project_.dir)) {
        std::string json, message;
        if (!recovery::read(project_.dir, scene, json)) continue;
        if (!recovery::write(project_.dir, path(scene), document(json), message)) problems.push_back(message);
        else if (path(scene) != scene) recovery::clear(project_.dir, scene);
    }
    currentScene_ = path(currentScene_);
    disk_ = document(disk_);
    changed.push_back(from);
    changed.push_back(to);
    acknowledgeFiles(changed);
    changed.resize(changed.size() - 2);
    project_.mainScene = path(project_.mainScene).generic_string();
    clipboard_ = document(clipboard_);

    const std::string before = history_.current().json;
    history_.rewrite(document);
    // Prefab instances also have to follow the rewritten prefab files.
    if (history_.current().json != before || (hasPrefabs() && !changed.empty()))
        replaceScene(std::string(history_.current().json), selectedUuids());
    if (!changed.empty())
        log("Updated references to " + to.generic_string() + " in " + std::to_string(changed.size()) +
            (changed.size() == 1 ? " file" : " files"));
    for (const auto& text : problems) log(text);
}

vke::SceneSerializer EditorApp::serializer() {
    vke::SceneSerializer io(scene(), renderer());
    io.skipEntity = editorCamId_;
    io.completeScript = [this](vke::ScriptSlot& slot) { scripts_.completeProps(slot); };
    return io;
}

std::string EditorApp::capture() {
    scene().forAll<vke::ScriptComponent>([this](vke::Entity&, vke::ScriptComponent& sc) {
        for (auto& slot : sc.slots) scripts_.captureProps(slot);
    });
    return serializer().serialize();
}

bool EditorApp::replaceScene(const std::string& json, const std::vector<uint64_t>& selection) {
    rememberView();
    viewport_.cancelDrag();
    std::string message;
    auto io = serializer();
    if (!io.deserialize(json, message)) {
        error("Cannot load the scene: " + message);
        return false;
    }
    for (const auto& text : io.warnings()) log(text, Console::Level::Warning);
    createEditorCamera();
    scripts_.instantiate(scene());
    selection_.clear();
    for (uint64_t uuid : selection)
        if (auto* e = scene().findByUuid(uuid)) selection_.add(e->id());
    reveal_ = true;
    return true;
}

bool EditorApp::saveScene() {
    if (state_ != State::Edit) return false;
    commitEdit();
    if (!syncScene()) return false;
    if (!conflicts_.empty()) {
        error("Review conflicting edits in Activity before saving.");
        bottom_ = Bottom::Activity;
        return false;
    }
    if (editingPrefab()) {
        int roots = 0;
        for (const auto& e : scene().entities()) roots += !e->parent() && e->id() != editorCamId_;
        if (roots != 1) {
            error("Save failed: a prefab needs exactly one top-level entity, this one has " + std::to_string(roots));
            return false;
        }
    }
    const auto& content = history_.current().json;
    const auto result = vke::tasks::save(project_.dir, currentScene_, disk_, content);
    if (!result.value("ok", false)) {
        error("Save failed: " + result.value("error", ""));
        return false;
    }
    disk_ = content;
    history_.markSaved();
    saveRecovery();
    errorMessage_.clear();
    log("Saved " + currentScene_.generic_string());
    return true;
}

std::vector<uint64_t> EditorApp::selectedUuids() {
    std::vector<uint64_t> uuids;
    for (uint32_t id : selection_.ids())
        if (auto* e = scene().find(id)) uuids.push_back(e->uuid());
    return uuids;
}

void EditorApp::select(uint32_t id) {
    selection_.set(id);
    filter_.clear();
    reveal_ = true;
}

void EditorApp::commitEdit() {
    history_.commit({capture(), selectedUuids()});
    editing_ = false;
    // Writing on every keystroke would be wasteful, but an idle on-demand
    // editor gets no later chance.
    if (renderMode() == vke::RenderMode::OnDemand)
        saveRecovery();
    else if (recoveryIn_ <= 0)
        recoveryIn_ = 1.5f;
}

void EditorApp::restoreEdit(bool redo) {
    if (editing_) commitEdit();
    if (redo ? !history_.canRedo() : !history_.canUndo()) return;
    const auto& entry = history_.target(redo);
    if (!replaceScene(entry.json, entry.selection)) return;
    history_.advance(redo);
    saveRecovery();
}

// ------------------------------------------------------------------ recovery

void EditorApp::saveRecovery() {
    recoveryIn_ = 0;
    if (!history_.dirty()) return recovery::clear(project_.dir, currentScene_);
    std::string message;
    if (!recovery::write(project_.dir, currentScene_, history_.current().json, message))
        log("Recovery copy failed: " + message);
}

void EditorApp::offerRecovery() {
    recovered_.clear();
    if (!recovery::read(project_.dir, currentScene_, recovered_)) return;
    if (recovered_ != history_.current().json) return; // drawProjectDialogs asks
    recovered_.clear();
    recovery::clear(project_.dir, currentScene_);
}

// ------------------------------------------------------------------- prefabs

bool EditorApp::hasPrefabs() {
    bool found = false;
    scene().forAll<vke::PrefabLink>([&](vke::Entity&, vke::PrefabLink&) { found = true; });
    return found;
}

void EditorApp::refreshPrefabs() {
    if (!hasPrefabs()) return;
    replaceScene(capture(), selectedUuids());
    commitEdit();
}

void EditorApp::createPrefab() {
    auto* root = scene().find(selection_.active());
    if (!root) return;
    std::string base;
    for (char c : root->name) base += c == '/' ? '-' : c;
    if (base.empty() || base.front() == '.') base = "Prefab";
    std::error_code ec;
    fs::create_directories(project_.dir / "prefabs", ec);
    fs::path file = fs::path("prefabs") / (base + ".prefab");
    for (int i = 2; fs::exists(project_.dir / file, ec); ++i)
        file = fs::path("prefabs") / (base + " " + std::to_string(i) + ".prefab");

    capture(); // refresh script values
    auto io = serializer();
    std::string message;
    const uint64_t uuid = root->uuid();
    const std::string json = io.createPrefab(*root, file.generic_string(), message);
    if (json.empty()) return error("Create prefab failed: " + message);
    acknowledgeFiles({file});
    for (const auto& text : io.warnings()) log(text);
    if (!replaceScene(json, {uuid})) return;
    commitEdit();
    log("Created " + file.generic_string());
}

uint32_t EditorApp::instantiatePrefab(const fs::path& relPath) {
    std::string message;
    const uint32_t id = serializer().instantiate(relPath.generic_string(), message);
    if (!id) error("Add prefab failed: " + message);
    scripts_.instantiate(scene());
    return id;
}

void EditorApp::rememberView() {
    if (auto* cam = scene().find(editorCamId_)) {
        editorCamPos_ = cam->transform().position;
        editorCamRot_ = cam->transform().rotation;
        editorOrthoSize_ = cam->get<vke::CameraComponent>()->orthoSize;
    }
}

void EditorApp::enterPlay() {
    if (state_ != State::Edit) return;
    // Never play yesterday's code: wait for a build that is still running, or
    // for changes nothing has compiled yet.
    if (scripts_.sourceStamp() != scriptStamp_) reloadScripts();
    if (scripts_.building()) {
        playWhenBuilt_ = true;
        return;
    }
    if (buildFailed_) log("Playing with the scripts that compiled last", Console::Level::Warning);
    commitEdit();
    watchProject(0, true);
    saveRecovery(); // a script may take the editor down with it
    snapshot_ = history_.current().json;
    rememberView();
    viewport_.cancelDrag();
    editMode_ = renderMode();
    setRenderMode(vke::RenderMode::Continuous);
    renderer().setCameraOverride(0);
    if (filterReady_) {
        renderer().postProcessTime = 0;
        renderer().setPostProcessEnabled(true);
    }
    input().setActions(project_.input);
    physics().gravity = project_.gravity;
    stopRequested_ = false;
    runtime_.start(currentScene_.generic_string());
    state_ = State::Play;
}

void EditorApp::stopPlay() {
    if (state_ != State::Play) return;
    runtime_.stop();
    setPlayPaused(false);
    resumeCapture_ = false;
    window().setCursorCaptured(false);
    editorCamId_ = 0; // the view was stored when Play started
    replaceScene(snapshot_, history_.current().selection);
    snapshot_.clear();
    renderer().postProcessTime = previewTime_;
    renderer().setPostProcessEnabled(filterReady_ && previewFilter_);
    state_ = State::Edit;
    setRenderMode(editMode_);
    watchProject(0, true);
}

// ------------------------------------------------------------------- scripts

void EditorApp::reloadScripts() {
    scriptStamp_ = scripts_.sourceStamp();
    watchIn_ = .5f;
    scripts_.startBuild();
}

void EditorApp::watchScripts(float dt) {
    if ((watchIn_ -= dt) > 0) return;
    watchIn_ = .5f;
    if (scripts_.sourceStamp() != scriptStamp_) reloadScripts();
}

void EditorApp::finishBuild() {
    const auto build = scripts_.finishedBuild();
    if (!build) return;
    const bool first = !scripts_.loaded();
    buildFailed_ = !build->ok && !build->empty;
    if (build->empty) {
        // The last script was deleted.
        if (!first) replaceScene(capture(), selectedUuids()), scripts_.unload(scene());
    } else if (!build->ok) {
        const int errors = console_.addCompilerOutput(build->log, project_.dir);
        error("Script compile failed" + (errors ? " with " + std::to_string(errors) + (errors == 1 ? " error" : " errors") : "") +
              (first ? "" : ". The last working version stays loaded."));
        playWhenBuilt_ = false;
    } else {
        console_.addCompilerOutput(build->log, project_.dir); // warnings
        const bool untouched = !dirty() && !history_.canUndo() && !history_.canRedo();
        std::string message;
        if (scripts_.swap(scene(), message)) {
            char text[96];
            std::snprintf(text, sizeof(text), "Scripts %s (%zu classes, %.1f s)", first ? "loaded" : "reloaded",
                          scripts_.classes().size(), build->seconds);
            log(text);
            refreshPrefabs();
            // New properties are not an edit of a freshly opened scene.
            if (untouched) history_.reset({capture(), selectedUuids()});
            if (errorMessage_.starts_with("Script")) errorMessage_.clear();
        } else {
            buildFailed_ = true;
            playWhenBuilt_ = false;
            error("Script load failed: " + message);
        }
    }
    checkProject();
    if (std::exchange(playWhenBuilt_, false)) enterPlay();
}

// ----------------------------------------------------------------- packaging

void EditorApp::package() {
    if (packaging_.valid()) return;
    if (dirty() && !saveScene()) return;
    bottom_ = Bottom::Console;
    log("Packaging " + project_.name + "...");
    packaging_ = std::async(std::launch::async, packageProject, project_.dir, project_.dir / "build");
}

void EditorApp::finishPackage() {
    if (!packaging_.valid() || packaging_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const PackageResult result = packaging_.get();
    console_.addCompilerOutput(result.compilerOutput, project_.dir);
    for (const auto& text : result.messages)
        if (result.ok) log(text, Console::Level::Warning);
        else error("Packaging failed: " + text);
    if (!result.ok) return;
    log("Packaged " + result.folder.string());
    if (!result.archive.empty()) log("Ready to share: " + result.archive.string());
}

void EditorApp::createEditorCamera() {
    auto& cam = scene().createEntity("__EditorCamera");
    auto& camera = cam.add<vke::CameraComponent>();
    camera.primary = false;
    camera.orthoSize = editorOrthoSize_;
    cam.transform().position = editorCamPos_;
    cam.transform().rotation = editorCamRot_;
    editorCamId_ = cam.id();
    renderer().setCameraOverride(editorCamId_);
    editorGui()->setFlyCamera(editorCamId_);
}
