#include "EditorApp.hpp"
#include "EditorStyle.hpp"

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
    assets_.onAddAsset = [this](const fs::path& rel) { addAssetToScene(rel); };
    assets_.onFileRenamed = [this](const fs::path& oldRel, const fs::path& newRel) {
        if (oldRel == currentScene_) currentScene_ = newRel;
    };
    assets_.onScriptsChanged = [this] { reloadScripts(); };
    assets_.onLog = [this](const std::string& text) { log(text); };

    if (!startupProject_.empty()) openProject(startupProject_);
}

void EditorApp::onUpdate(float dt) {
    if (window().shouldClose() && dirty()) {
        glfwSetWindowShouldClose(window().handle(), GLFW_FALSE);
        if (state_ == State::Play) stopPlay();
        request(Action::Quit);
    }
    if (state_ == State::Play) {
        scripts_.update(scene(), dt);
        renderer().postProcessTime += dt;
        if (window().keyDown(vke::Key::Escape)) stopPlay();
    } else if (state_ == State::Edit) {
        editorGui()->processInput(*this, dt);
    }
}

void EditorApp::onGui() {
    if (state_ == State::NoProject) {
        drawNoProjectWindow();
    } else if (state_ == State::Play) {
        ui::beginPanel("##playing", {ImGui::GetIO().DisplaySize.x / 2 - 60, 12}, {120, 42}, {6, 6});
        if (ui::button(ui::Icon::Stop, "Stop", true)) stopPlay();
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Esc");
        ImGui::End();
    } else {
        drawWorkspace();
        if (editing_ && !ImGui::IsAnyItemActive() && !viewport_.dragging()) commitEdit();
    }
    // Defer switches until all panels are done using their entity references.
    drawProjectDialogs();
    if (pending_ != Action::None && !dirty()) proceed();
}

void EditorApp::onSceneRendered() {
    if (state_ == State::Edit && !scene().is2D && viewport_.size.y > 0)
        if (auto* camera = scene().find(editorCamId_))
            viewport_.drawGrid(renderer(), *camera, false);
}

void EditorApp::request(Action action, fs::path path) {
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
        close();
        break;
    case Action::None:
        break;
    }
}

void EditorApp::log(const std::string& text) {
    console_.push_back(text);
    if (console_.size() > 500) console_.erase(console_.begin(), console_.begin() + 100);
    consoleToBottom_ = true;
}

void EditorApp::error(const std::string& text) {
    log(text);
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
    std::string message;
    vke::Scene next;
    // Keep the current project intact until the incoming scene can be read.
    const std::string oldRoot = renderer().assetRoot();
    try {
        if (!Project::load(fs::absolute(dir).lexically_normal(), loaded, message))
            return error("Open project failed: " + message);
        renderer().setAssetRoot(loaded.dir.string());
        next.is2D = loaded.is2D;
        if (!vke::SceneSerializer(next, renderer())
                 .loadFromFile(loaded.dir / loaded.mainScene, message)) {
            renderer().setAssetRoot(oldRoot);
            return error("Scene load failed: " + message);
        }
    } catch (const std::exception& ex) {
        renderer().setAssetRoot(oldRoot);
        return error(std::string("Open project failed: ") + ex.what());
    }

    renderer().waitIdle();
    scripts_.unload(scene());
    scene() = std::move(next);
    renderer().setPostProcessEnabled(false);
    project_ = std::move(loaded);
    bottom_ = Bottom::Project;
    errorMessage_.clear();
    console_.clear();
    for (const auto& s : project_.shaders) {
        if (s.name.empty()) continue;
        renderer().registerShader(s.name, s.vert, s.frag);
        log("Registered shader " + s.name);
    }
    if (project_.hasPostProcess) {
        renderer().setPostProcessShader(project_.postVert, project_.postFrag);
        renderer().setPostProcessEnabled(false);
        renderer().postProcessStrength = project_.postStrength;
        renderer().postProcessParams = project_.postParams;
    }
    scripts_.setProjectDir(project_.dir);
    std::string buildLog;
    if (scripts_.compile(buildLog)) {
        if (!buildLog.empty()) log(buildLog);
        std::string loadLog;
        if (scripts_.load(loadLog))
            log("Scripts loaded (" + std::to_string(scripts_.classes().size()) + " classes)");
        else
            error("Script load failed: " + loadLog);
    } else if (!buildLog.starts_with("no .cpp files")) {
        error("Script compile failed:\n" + buildLog);
    }
    currentScene_ = project_.mainScene;
    assets_.open(project_.dir, project_.name, project_.is2D);
    beginEditing();
    viewport_.reset(*scene().find(editorCamId_), scene().is2D);
    rememberProject();
    log("Opened project " + project_.name + " (" + project_.dir.string() + ")");
}

void EditorApp::openScene(const fs::path& relPath) {
    if (state_ != State::Edit) return;
    vke::Scene next;
    next.is2D = project_.is2D;
    std::string message;
    try {
        if (!vke::SceneSerializer(next, renderer()).loadFromFile(project_.dir / relPath, message))
            return error("Scene load failed: " + message);
    } catch (const std::exception& ex) {
        return error(std::string("Scene load failed: ") + ex.what());
    }
    rememberView();
    scene() = std::move(next);
    currentScene_ = relPath;
    beginEditing();
    log("Opened scene " + relPath.generic_string());
}

void EditorApp::beginEditing() {
    state_ = State::Edit;
    editing_ = false;
    inspected_ = 0;
    filter_.clear();
    viewport_.cancelDrag();
    createEditorCamera();
    scripts_.instantiate(scene());
    selected_ = 0;
    for (const auto& e : scene().entities()) {
        if (scene().is2D ? e->has<vke::SpriteComponent>() : e->has<vke::MeshRendererComponent>()) {
            if (!selected_ || e->has<vke::ScriptComponent>()) selected_ = e->id();
            if (e->has<vke::ScriptComponent>()) break;
        }
    }
    history_.reset({capture(), selectionIndex()});
}

void EditorApp::addAssetToScene(const fs::path& relPath) {
    if (state_ != State::Edit) return;
    try {
        if (scene().is2D) {
            auto texture = renderer().loadTexture(relPath.generic_string());
            auto& e = scene().createEntity(relPath.stem().string());
            if (auto* camera = scene().find(editorCamId_))
                e.transform().position = camera->transform().position;
            e.transform().scale.x = static_cast<float>(texture->width()) / texture->height();
            auto& sprite = e.add<vke::SpriteComponent>();
            sprite.texturePath = relPath.generic_string();
            sprite.texture = std::move(texture);
        } else {
            auto mesh = renderer().loadModel(relPath.generic_string());
            auto& e = scene().createEntity(relPath.stem().string());
            e.add<vke::MeshRendererComponent>().mesh = std::move(mesh);
        }
        selected_ = scene().entities().back()->id();
        filter_.clear();
        reveal_ = true;
        commitEdit();
        log("Added " + relPath.generic_string() + " to the scene");
    } catch (const std::exception& ex) {
        error(std::string("Asset load failed: ") + ex.what());
    }
}

std::string EditorApp::capture() {
    scene().forEach<vke::ScriptComponent>([this](vke::Entity&, vke::ScriptComponent& sc) {
        for (auto& slot : sc.slots) scripts_.captureProps(slot);
    });
    return vke::SceneSerializer(scene(), renderer()).serialize(editorCamId_);
}

bool EditorApp::saveScene() {
    if (state_ != State::Edit) return false;
    commitEdit();
    const auto file = project_.dir / currentScene_;
    if (!vke::SceneSerializer(scene(), renderer()).saveToFile(file, editorCamId_)) {
        error("Save failed: cannot write " + file.string());
        return false;
    }
    history_.markSaved();
    errorMessage_.clear();
    log("Saved " + file.string());
    return true;
}

int EditorApp::selectionIndex() {
    int index = 0;
    for (auto& entity : scene().entities()) {
        if (entity->id() == editorCamId_) continue;
        if (entity->id() == selected_) return index;
        ++index;
    }
    return -1;
}

void EditorApp::selectIndex(int index) {
    selected_ = 0;
    for (auto& entity : scene().entities()) {
        if (entity->id() == editorCamId_) continue;
        if (index-- == 0) {
            selected_ = entity->id();
            break;
        }
    }
    reveal_ = true;
}

void EditorApp::commitEdit() {
    history_.commit({capture(), selectionIndex()});
    editing_ = false;
}

void EditorApp::restoreEdit(bool redo) {
    if (editing_) commitEdit();
    if (redo ? !history_.canRedo() : !history_.canUndo()) return;
    const auto& entry = history_.target(redo);
    rememberView();
    viewport_.cancelDrag();
    std::string message;
    if (!vke::SceneSerializer(scene(), renderer()).deserialize(entry.json, message))
        return error("Cannot restore edit: " + message);
    createEditorCamera();
    scripts_.instantiate(scene());
    history_.advance(redo);
    selectIndex(entry.selection);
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
    commitEdit();
    snapshot_ = history_.current().json;
    rememberView();
    viewport_.cancelDrag();
    editMode_ = renderMode();
    setRenderMode(vke::RenderMode::Continuous);
    renderer().setCameraOverride(0);
    if (project_.hasPostProcess) {
        renderer().postProcessTime = 0;
        renderer().setPostProcessEnabled(true);
    }
    scripts_.start(scene());
    state_ = State::Play;
}

void EditorApp::stopPlay() {
    if (state_ != State::Play) return;
    network().disconnect();
    window().setCursorCaptured(false);
    std::string message;
    if (!vke::SceneSerializer(scene(), renderer()).deserialize(snapshot_, message))
        error("Stop failed to restore the scene: " + message);
    snapshot_.clear();
    renderer().setPostProcessEnabled(false);
    createEditorCamera();
    scripts_.instantiate(scene());
    selectIndex(history_.current().selection);
    state_ = State::Edit;
    setRenderMode(editMode_);
}

void EditorApp::reloadScripts() {
    if (state_ != State::Edit) return;
    std::string buildLog;
    if (scripts_.reload(scene(), buildLog)) {
        if (!buildLog.empty()) log(buildLog);
        log("Scripts reloaded (" + std::to_string(scripts_.classes().size()) + " classes)");
    } else
        error("Script reload failed:\n" + buildLog);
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
