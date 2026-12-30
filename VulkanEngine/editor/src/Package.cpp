#include "Package.hpp"
#include "Project.hpp"

#include <vke/Assets.hpp>
#include <vke/Paths.hpp>
#include <vke/File.hpp>
#include <vke/ScriptHost.hpp>

#include <cstdlib>
#include <set>

namespace fs = std::filesystem;

#ifndef VKE_PLAYER_DIR
#define VKE_PLAYER_DIR ""
#endif

namespace {
std::string shellQuoted(const fs::path& p) {
    std::string out = "'";
    for (char c : p.string()) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

void place(const fs::path& from, const fs::path& to) {
    fs::create_directories(to.parent_path());
    fs::copy_file(from, to, fs::copy_options::overwrite_existing);
}

// Removes the working folder however packaging ends.
struct Scratch {
    fs::path dir;
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
} // namespace

PackageResult packageProject(const fs::path& project, const fs::path& destination) {
    PackageResult result;
    auto fail = [&](const std::string& message) {
        result.ok = false;
        result.messages.push_back(message);
        return result;
    };
    try {
        Project settings;
        std::string error;
        if (!Project::load(project, settings, error)) return fail(error);
        if (!buildShaders(project, result.compilerOutput)) return fail("Project shaders do not compile");
        std::string name;
        for (char c : settings.name) name += c == '/' || c == '\0' ? '-' : c;
        if (name.empty() || name.front() == '.') name = "Game";

        const fs::path player = fs::path(VKE_PLAYER_DIR);
        if (!fs::exists(player / "vke-player")) return fail("The player is missing. Build the vke-player target first.");

        // Never delete something that is not an earlier package.
        result.folder = destination / name;
        if (fs::exists(result.folder) && !fs::exists(result.folder / "game" / "project.json"))
            return fail(result.folder.string() + " exists and is not a packaged game");

        fs::create_directories(destination);
        std::string pattern = (destination / ".packaging-XXXXXX").string();
        if (!::mkdtemp(pattern.data())) return fail("Cannot create package staging directory");
        const Scratch scratch{pattern};
        const fs::path out = scratch.dir / name, game = out / "game";
        fs::create_directories(game);

        const auto build = vke::ScriptHost::build(project, game / "scripts.so", true);
        if (!build.ok && !build.empty) {
            result.compilerOutput = build.log;
            return fail("The scripts do not compile");
        }

        const fs::path output = fs::weakly_canonical(destination);
        for (fs::recursive_directory_iterator it(project), end; it != end; ++it) {
            const fs::path rel = it->path().lexically_relative(project);
            if (it->is_directory()) {
                // Skip .vke and .git, sources, and packages made earlier.
                if (rel.filename().string().starts_with('.') || rel == "scripts" ||
                    rel == "tests" || rel == "art" || rel == "build" ||
                    fs::weakly_canonical(it->path()) == output)
                    it.disable_recursion_pending();
            } else if (it->is_regular_file() && !rel.filename().string().starts_with('.') &&
                       rel.extension() != ".md" && rel.extension() != ".vert" && rel.extension() != ".frag" &&
                       rel.extension() != ".glsl" && rel != "scripts.so" && rel != "template.json" &&
                       vke::assetKind(rel) != vke::AssetKind::Script)
                place(it->path(), game / rel);
        }

        const fs::path engine = vke::buildPaths().assets;
        for (const auto& shader : fs::directory_iterator(engine / "shaders"))
            if (shader.path().extension() == ".spv") place(shader.path(), out / "assets/shaders" / shader.path().filename());
        place(engine / "editor/Roboto-Medium.ttf", out / "assets/fonts/Roboto-Medium.ttf");
        // Scenes may use files that come with the engine.
        std::set<std::string> missing;
        for (const auto& used : vke::missingAssets(project, [&](const std::string& path) {
            return fs::exists(project / path) || fs::exists(project / (path + ".spv"));
        })) {
            if (fs::exists(engine / used.path)) place(engine / used.path, out / "assets" / used.path);
            else if (missing.insert(used.path).second)
                result.messages.push_back("Missing asset: " + used.path + " (used by " + used.file.generic_string() + ")");
        }

        place(player / "vke-player", out / name);
        if (fs::exists(player / "lib"))
            for (const auto& library : fs::directory_iterator(player / "lib"))
                place(library.path(), out / "lib" / library.path().filename());

        // Preserve the last complete game if publication fails.
        const bool replace = fs::exists(result.folder);
        if (replace) fs::rename(result.folder, scratch.dir / ".previous");
        try {
            fs::rename(out, result.folder);
        } catch (...) {
            if (replace) fs::rename(scratch.dir / ".previous", result.folder);
            throw;
        }
        result.archive = destination / (name + "-linux.tar.gz");
        const std::string command = "tar -C " + shellQuoted(destination) + " -czf " + shellQuoted(result.archive) + " " + shellQuoted("./" + name) + " 2>&1";
        if (std::system(command.c_str()) != 0) {
            result.messages.push_back("Could not create " + result.archive.filename().string());
            result.archive.clear();
        }
        result.ok = true;
    } catch (const std::exception& ex) {
        return fail(ex.what());
    }
    return result;
}
