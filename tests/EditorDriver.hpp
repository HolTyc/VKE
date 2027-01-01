#pragma once

// Runs the real editor without a window and feeds it mouse and keyboard
// events. Tests look at the scene, the files and the undo history, and can
// write a picture of any step: set VKE_TEST_SHOTS to a folder.

#include "EditorApp.hpp"

#include <vke/File.hpp>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

struct EditorDriver {
    std::unique_ptr<EditorApp> app;

    explicit EditorDriver(const std::filesystem::path& project) {
        vke::AppConfig config;
        config.width = 1440;
        config.height = 900;
        app = std::make_unique<EditorApp>(config);
        app->setStartupProject(project);
        app->start();
        glfwSetWindowSize(app->window().handle(), 1440, 900); // the editor adapts to the screen
        frames(3);
        build();
    }
    // Waits until the scripts have compiled.
    void build() {
        for (int i = 0; app->scripts_.building(); ++i) {
            if (i > 6000) throw std::runtime_error("The script build does not finish");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            frames(1);
        }
        frames(2);
    }
    void package() {
        app->package();
        while (app->packaging_.valid()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            frames(1);
        }
    }
    ~EditorDriver() { app->finish(); }

    // Creates a project from a template in a new folder.
    static std::filesystem::path project(const std::filesystem::path& dir, const std::string& name,
                                         const std::string& templateName) {
        std::string error;
        if (!Project::scaffold(dir / name, name, std::filesystem::path(VKE_EDITOR_TEMPLATE_DIR) / templateName,
                               error))
            throw std::runtime_error(error);
        return dir / name;
    }

    vke::Scene& scene() { return app->scene(); }
    vke::Entity& entity(const std::string& name) {
        auto* e = scene().findByName(name);
        if (!e) throw std::runtime_error("No entity called " + name);
        return *e;
    }

    // ---- input ---------------------------------------------------------------
    void frames(int count, float dt = 1.f / 60) {
        for (int i = 0; i < count; ++i) app->step(dt);
    }
    void moveTo(glm::vec2 p) {
        glfwSetCursorPos(app->window().handle(), p.x, p.y);
        ImGui::GetIO().AddMousePosEvent(p.x, p.y);
        frames(1);
    }
    void button(bool down, int which = 0) {
        ImGui::GetIO().AddMouseButtonEvent(which, down);
        frames(1);
    }
    void click(glm::vec2 p, int which = 0) {
        moveTo(p);
        button(true, which);
        button(false, which);
        frames(1);
    }
    void drag(glm::vec2 from, glm::vec2 to, bool release = true) {
        moveTo(from);
        button(true);
        for (int i = 1; i <= 10; ++i) moveTo(from + (to - from) * (i / 10.f));
        if (release) button(false);
        frames(1);
    }
    void hold(ImGuiKey modifier, bool down) {
        ImGui::GetIO().AddKeyEvent(modifier, down);
        frames(1);
    }
    void key(ImGuiKey key, ImGuiKey modifier = ImGuiKey_None) {
        if (modifier != ImGuiKey_None) hold(modifier, true);
        ImGui::GetIO().AddKeyEvent(key, true);
        frames(1);
        ImGui::GetIO().AddKeyEvent(key, false);
        frames(1);
        if (modifier != ImGuiKey_None) hold(modifier, false);
    }

    // ---- positions on screen ----------------------------------------------------
    glm::vec2 at(const glm::vec3& world) {
        const auto& view = app->viewport_;
        auto& camera = *scene().find(app->editorCamId_);
        const auto& lens = *camera.get<vke::CameraComponent>();
        const float aspect = view.size.x / view.size.y, h = lens.orthoSize;
        glm::mat4 p = scene().is2D ? glm::ortho(-h * aspect, h * aspect, -h, h, -1.f, 1.f)
                                   : glm::perspective(glm::radians(lens.fov), aspect, lens.nearClip, lens.farClip);
        p[1][1] *= -1;
        const glm::vec4 clip = p * glm::inverse(camera.transform().matrix()) * glm::vec4(world, 1);
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        if (clip.w <= 0 || glm::any(glm::greaterThan(glm::abs(ndc), glm::vec2(1))))
            throw std::runtime_error("The test points outside the viewport");
        return view.pos + (.5f + ndc * .5f) * view.size;
    }
    glm::vec2 at(const vke::Entity& e) { return at(e.worldPosition()); }
    // The middle of a row in the hierarchy.
    glm::vec2 row(const std::string& name) {
        const auto& rows = app->rows_;
        const auto it = std::find(rows.begin(), rows.end(), entity(name).id());
        if (it == rows.end()) throw std::runtime_error(name + " is not visible in the hierarchy");
        for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find("##entities") != std::string::npos)
                return {w->Pos.x + 90, w->DC.CursorStartPos.y + (it - rows.begin()) * 33.f + 12};
        throw std::runtime_error("The hierarchy is hidden");
    }

    // An item in the Project panel, which has to be showing its folder.
    glm::vec2 file(const std::string& name) {
        auto& browser = app->assets_;
        const auto entries = browser.listDir(browser.current_);
        const auto it = std::find_if(entries.begin(), entries.end(), [&](auto& e) { return e.name == name; });
        if (it == entries.end()) throw std::runtime_error(name + " is not in the open folder");
        for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
            if (!w->Active || std::string(w->Name).find("##files") == std::string::npos) continue;
            const auto& style = ImGui::GetStyle();
            const float cellW = browser.iconSize_ + (w->Size.x < 500 ? 30.f : 54.f);
            const float cellH = browser.iconSize_ + ImGui::GetFontSize() + 12;
            const int columns = std::max(1, int(w->WorkRect.GetWidth() / (cellW + style.ItemSpacing.x)));
            const int i = int(it - entries.begin());
            return {w->DC.CursorStartPos.x + (i % columns) * (cellW + style.ItemSpacing.x) + cellW / 2,
                    w->DC.CursorStartPos.y + (i / columns) * (cellH + style.ItemSpacing.y) + cellH / 2};
        }
        throw std::runtime_error("The Project panel is hidden");
    }
    void showFolder(const std::filesystem::path& rel) {
        app->assets_.navigateTo((app->project_.dir / rel).lexically_normal());
        frames(2);
    }
    // Renames like the Project panel does.
    void renameFile(const std::filesystem::path& from, const std::filesystem::path& to) {
        app->assets_.move(app->project_.dir / from, app->project_.dir / to);
        frames(2);
    }
    std::vector<std::filesystem::path> usersOf(const std::filesystem::path& path) { return app->usersOf(path); }
    const vke::Texture* thumbnail(const std::filesystem::path& rel) {
        return app->thumbnails_->get(app->project_.dir / rel);
    }

    // Presses a button in a modal, given its distance from the lower left corner.
    void clickModal(const char* title, float x) {
        const ImGuiWindow* popup = ImGui::FindWindowByName(title);
        if (!popup || !popup->Active) throw std::runtime_error(std::string("No dialog called ") + title);
        click({popup->Pos.x + x, popup->Pos.y + popup->Size.y - 32});
    }

    // ---- editor state ------------------------------------------------------------
    vke::ScriptHost& scripts() { return app->scripts_; }
    EditorApp* operator->() { return app.get(); }
    Viewport& viewport() { return app->viewport_; }
    Selection& selection() { return app->selection_; }
    SceneHistory& history() { return app->history_; }
    std::string& recovered() { return app->recovered_; }
    const std::filesystem::path& currentScene() { return app->currentScene_; }
    const std::string& errorMessage() { return app->errorMessage_; }
    std::string console() {
        std::string all;
        for (const auto& line : app->console_.lines()) all += line.text + "\n";
        return all;
    }
    bool dirty() { return app->dirty(); }
    bool playing() { return app->state_ == EditorApp::State::Play; }
    int steps() { return app->runtime_.steps(); }
    void play() { key(ImGuiKey_F5); }
    bool building() { return app->scripts_.building(); }
    bool paused() { return app->playPaused_; }
    void onOpenFile(std::function<void(const std::filesystem::path&, int)> open) { app->openFile_ = std::move(open); }
    // The first console line that contains some text.
    glm::vec2 consoleLine(const std::string& text) {
        app->bottom_ = EditorApp::Bottom::Console;
        frames(3);
        const auto& lines = app->console_.lines();
        const auto it = std::find_if(lines.begin(), lines.end(), [&](auto& l) { return l.text.find(text) != std::string::npos; });
        if (it == lines.end()) throw std::runtime_error("The console does not mention " + text);
        for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find("##console_lines") != std::string::npos) {
                const float row = ImGui::GetTextLineHeightWithSpacing();
                w->ScrollTarget.y = float(it - lines.begin()) * row; // bring it into view
                w->ScrollTargetCenterRatio.y = 0;
                frames(2);
                return {w->Pos.x + 60, w->DC.CursorStartPos.y + (it - lines.begin()) * row + row / 2 - 2};
            }
        throw std::runtime_error("The console is hidden");
    }
    void stop() { app->stopPlay(); }
    // Presses the Stop button like a user would.
    void clickStop() {
        const ImGuiWindow* controls = ImGui::FindWindowByName("##playing");
        if (!controls || !controls->Active) throw std::runtime_error("There is no Stop button");
        click({controls->Pos.x + 30, controls->Pos.y + controls->Size.y / 2});
    }
    void undo() { key(ImGuiKey_Z, ImGuiMod_Ctrl); }
    void redo() { key(ImGuiKey_Y, ImGuiMod_Ctrl); }
    void save() { key(ImGuiKey_S, ImGuiMod_Ctrl); }
    void showActivity(bool notes = false) {
        app->bottom_ = EditorApp::Bottom::Activity;
        app->notesTab_ = notes;
        frames(3);
    }
    void lockSelection(bool locked) { app->setSelectedLocks(locked); }
    void pollFiles() { app->watchProject(0, true); frames(2); }
    const Project& settings() const { return app->project_; }
    // Widget positions relative to a panel in the active ImGui layout.
    glm::vec2 panel(const char* name, float x, float y) {
        for (auto* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find(name) != std::string::npos)
                return {w->Pos.x + x, w->Pos.y + y};
        throw std::runtime_error(std::string("No visible panel ") + name);
    }

    // Renders a frame and returns its pixels as RGB rows.
    std::vector<unsigned char> pixels(const std::filesystem::path& scratch) {
        app->renderer().screenshot(scratch.string());
        frames(2);
        std::string text, magic;
        if (!vke::readFile(scratch, text)) throw std::runtime_error("No screenshot was written");
        int w = 0, h = 0, max = 0, start = 0;
        if (std::sscanf(text.c_str(), "P6 %d %d %d%n", &w, &h, &max, &start) != 3)
            throw std::runtime_error("Unexpected screenshot format");
        return {text.begin() + start + 1, text.end()};
    }

    void shot(const std::string& name) {
        const char* folder = std::getenv("VKE_TEST_SHOTS");
        if (!folder) return;
        app->renderer().screenshot(std::string(folder) + "/" + name + ".ppm");
        frames(2);
    }

    // ---- actions behind menus -----------------------------------------------------
    void previewFilter(bool on) { app->previewFilter(on); frames(2); }
    void createPrefab() { app->createPrefab(); }
    void addAsset(const std::filesystem::path& path) { app->addAsset(path, nullptr); }
    void openScene(const std::filesystem::path& path) {
        app->request(EditorApp::Action::OpenScene, path);
        frames(3);
    }
    void refreshPrefabs() { app->refreshPrefabs(); }
    vke::SceneSerializer serializer() { return app->serializer(); }
    bool replaceScene(const std::string& json) { return app->replaceScene(json, app->selectedUuids()); }
    void commit() { app->commitEdit(); }
};
