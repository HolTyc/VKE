// Runs a project as a game. Next to the executable are the engine's assets/,
// lib/ and the project in game/ (see editor/src/Package.cpp). Another project
// folder can be given as the only argument.

#include "Project.hpp"

#include <vke/ScriptHost.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/vke.hpp>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>

namespace fs = std::filesystem;

namespace vke {
// Replaces the engine's own, which knows the folders of the build machine.
const BuildPaths& buildPaths() {
    static const BuildPaths none{"assets", "", ""};
    return none;
}
} // namespace vke

namespace {
class Player : public vke::Application {
public:
    Player(const vke::AppConfig& config, Project project) : Application(config), project_(std::move(project)) {}
    // Scripts live in a library that closes before the scene would destroy them.
    ~Player() override { scripts_.unload(scene()); }

    void run() {
        start();
        while (step()) {}
        runtime_.stop();
        finish();
    }

private:
    void onStart() override {
        if (const auto font = vke::assetPath("fonts/Roboto-Medium.ttf"); fs::exists(font)) {
            ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str(), 36);
            ImGui_ImplVulkan_CreateFontsTexture();
        }
        ImGui::GetIO().IniFilename = nullptr;
        renderer().setAssetRoot(project_.dir.string());
        for (const auto& s : project_.shaders)
            if (!s.name.empty()) renderer().registerShader(s.name, s.vert, s.frag);
        if (project_.hasPostProcess) {
            renderer().setPostProcessShader(project_.postVert, project_.postFrag);
            renderer().postProcessStrength = project_.postStrength;
            renderer().postProcessParams = project_.postParams;
        }
        std::string message;
        if (const auto library = project_.dir / "scripts.so"; fs::exists(library) && !scripts_.loadLibrary(library, message))
            throw std::runtime_error(message);
        scene().is2D = project_.is2D;
        vke::SceneSerializer reader(scene(), renderer());
        if (!reader.loadFromFile(project_.dir / project_.mainScene, message)) throw std::runtime_error(message);
        for (const auto& text : reader.warnings()) std::fprintf(stderr, "%s\n", text.c_str());
        scripts_.instantiate(scene());
        input().setActions(project_.input);
        physics().gravity = project_.gravity;
        // Escape closes the game unless the game has its own use for it.
        for (const auto& action : project_.input)
            for (const auto* side : {&action.positive, &action.negative})
                escapeQuits_ &= std::find(side->begin(), side->end(), "Escape") == side->end();
        runtime_.start(project_.mainScene);
    }

    void onUpdate(float dt) override {
        runtime_.update(dt);
        renderer().postProcessTime += dt;
        const bool f11 = window().keyDown(GLFW_KEY_F11);
        if (f11 && !f11_) setFullscreen(!isFullscreen());
        f11_ = f11;
        if (escapeQuits_ && window().keyDown(GLFW_KEY_ESCAPE)) close();
    }

    Project project_;
    vke::ScriptHost scripts_{this};
    vke::GameRuntime runtime_{*this, scripts_};
    bool escapeQuits_ = true, f11_ = false;
};
} // namespace

int main(int argc, char** argv) {
    std::error_code ec;
    const fs::path here = fs::read_symlink("/proc/self/exe", ec).parent_path();
    // Beside the game when packaged, one folder up in a build directory.
    vke::setAssetDir((fs::exists(here / "assets/shaders") ? here / "assets" : here / "../assets").string());

    Project project;
    std::string error;
    if (!Project::load(argc > 1 ? fs::absolute(argv[1]) : here / "game", project, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    vke::AppConfig config;
    config.title = project.name;
    config.width = project.width;
    config.height = project.height;
    config.fullscreen = project.fullscreen;
    config.editor = false;
    config.gui = true; // for Script::drawText
    std::unique_ptr<Player> game;
    try {
        game = std::make_unique<Player>(config, std::move(project));
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s needs a graphics driver with Vulkan support: %s\n", config.title.c_str(), ex.what());
        return 1;
    }
    try {
        game->run();
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s stopped: %s\n", config.title.c_str(), ex.what());
        return 1;
    }
}
