#pragma once

// A VKE project on disk:
//   <dir>/project.json    name, main scene, optional shaders/post-process
//   <dir>/scenes/         *.scene (JSON, see SceneSerializer)
//   <dir>/scripts/        C++ scripts, hot-compiled by ScriptHost
//   <dir>/assets/         models etc., resolved via Renderer3D::setAssetRoot
//   <dir>/.vke/           build artifacts (compiled scripts.so), gitignored

#include <vke/Input.hpp>

#include <glm/glm.hpp>

#include <filesystem>
#include <string>
#include <vector>

// One entry of editor/templates/: a directory with a template.json manifest
// ({"title", "description", "order"}) plus the files a new project starts
// with. Adding a template = adding a folder; no code changes needed.
struct ProjectTemplate {
    std::filesystem::path dir;
    std::string title;
    std::string description;
    bool is2D = false;
    int order = 100; // sort key in the New Project dialog
};

struct Project {
    struct ShaderEntry {
        std::string name, vert, frag; // .spv paths, project-relative
        bool skinned = false;         // for animated models
    };

    std::filesystem::path dir;
    std::string name;
    std::string mainScene = "scenes/main.scene";

    bool is2D = false;
    bool hasPostProcess = false, postData = false;
    std::string postVert, postFrag; // .spv paths, project-relative
    float postStrength = 1.0f;
    glm::vec4 postParams{0.0f};

    std::vector<ShaderEntry> shaders;

    std::vector<vke::InputAction> input = vke::Input::defaults();
    glm::vec3 gravity{0, -9.81f, 0};
    uint32_t width = 1280, height = 720; // of the packaged game's window
    bool fullscreen = false;
    // Writes input, gravity and window to project.json and keeps everything else.
    bool saveSettings(std::string& error) const;

    // Parses <dir>/project.json.
    static bool load(const std::filesystem::path& dir, Project& out, std::string& error);

    // Template directories under `templatesRoot`, sorted by order then title.
    // Names of the documentation topics (*.md) in a folder, sorted.
    static std::vector<std::string> docTopics(const std::filesystem::path& folder);
    static std::vector<ProjectTemplate> listTemplates(
        const std::filesystem::path& templatesRoot);

    // Creates a new project at `dir` from a template: every template file is
    // copied with {{NAME}} replaced by `name` ("gitignore" lands as
    // ".gitignore", template.json is skipped) and the standard
    // scenes/scripts/assets/.vke folders are created.
    static bool scaffold(const std::filesystem::path& dir, const std::string& name,
                         const std::filesystem::path& templateDir, std::string& error);
};

// Compile project GLSL to adjacent .spv files. A failed build never replaces
// a working shader. Paths in project.json may use either extension.
bool buildShaders(const std::filesystem::path& projectRoot, std::string& log);
