#include "Project.hpp"

#include <vke/Paths.hpp>
#include <vke/File.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <unistd.h>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

#ifndef VKE_EDITOR_TEMPLATE_DIR
#define VKE_EDITOR_TEMPLATE_DIR ""
#endif

namespace {

using vke::readFile;

bool writeFile(const fs::path& path, const std::string& content) {
    std::ofstream out(path);
    if (!out) return false;
    out << content;
    return static_cast<bool>(out);
}

void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size())
        s.replace(pos, from.size(), to);
}

bool inside(const fs::path& path, const fs::path& folder) {
    const auto rel = path.lexically_relative(folder);
    return !rel.empty() && *rel.begin() != "..";
}

// How a project calls the vke tool. Relative when both are in the engine's
// repository, so that a committed project works in every checkout.
std::string toolPath(const fs::path& project, const fs::path& repository) {
    std::error_code ec;
    const auto tool = fs::read_symlink("/proc/self/exe", ec).replace_filename("vke");
    const auto root = fs::weakly_canonical(repository, ec);
    const auto dir = fs::weakly_canonical(fs::absolute(project, ec), ec);
    if (!root.empty() && inside(tool, root) && inside(dir, root)) return tool.lexically_relative(dir).string();
    return tool.string();
}

} // namespace

bool Project::load(const fs::path& dir, Project& out, std::string& error) try {
    std::string text;
    if (!readFile(dir / "project.json", text)) {
        error = "no project.json in " + dir.string();
        return false;
    }

    json j = json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object()) {
        error = dir.string() + "/project.json must contain a JSON object";
        return false;
    }

    // Projects created before the unified editor are all 3D.
    const auto dimension = j.contains("dimension") ? j["dimension"] : json("3D");
    if (dimension != "2D" && dimension != "3D") {
        error = "project.json dimension must be 2D or 3D";
        return false;
    }
    out = Project{};
    out.is2D = dimension == "2D";
    out.dir = dir;
    out.name = j.value("name", dir.filename().string());
    out.mainScene = j.value("mainScene", std::string("scenes/main.scene"));

    auto shader = [](std::string value) {
        if (value.ends_with(".vert") || value.ends_with(".frag")) value += ".spv";
        return value;
    };
    if (j.contains("postProcess")) {
        const json& pp = j["postProcess"];
        out.postVert = shader(pp.value("vert", ""));
        out.postFrag = shader(pp.value("frag", ""));
        out.hasPostProcess = !out.postVert.empty() && !out.postFrag.empty();
        out.postData = pp.value("data", false);
        if (out.postData && out.is2D) {
            error = "postProcess.data requires a 3D project";
            return false;
        }
        out.postStrength = pp.value("strength", 1.0f);
        if (pp.contains("params") && pp["params"].is_array() && pp["params"].size() >= 4)
            out.postParams = {pp["params"][0].get<float>(), pp["params"][1].get<float>(),
                              pp["params"][2].get<float>(), pp["params"][3].get<float>()};
    }

    if (j.contains("shaders"))
        for (const json& s : j["shaders"])
            out.shaders.push_back({s.value("name", ""), shader(s.value("vert", "")), shader(s.value("frag", "")),
                                   s.value("skinned", false)});

    if (auto g = j.find("gravity"); g != j.end() && g->is_array() && g->size() >= 3)
        for (int i = 0; i < 3; ++i)
            if ((*g)[i].is_number()) out.gravity[i] = (*g)[i].get<float>();
    if (auto window = j.find("window"); window != j.end() && window->is_object()) {
        auto size = [&](const char* key, uint32_t& out) {
            if (auto it = window->find(key); it != window->end() && it->is_number())
                out = static_cast<uint32_t>(std::clamp(it->get<double>(), 160.0, 16384.0));
        };
        size("width", out.width);
        size("height", out.height);
        if (auto it = window->find("fullscreen"); it != window->end() && it->is_boolean()) out.fullscreen = it->get<bool>();
    }
    if (auto input = j.find("input"); input != j.end() && input->is_object()) {
        auto names = [](const json& list) {
            std::vector<std::string> out;
            if (list.is_array())
                for (const json& name : list)
                    if (name.is_string()) out.push_back(name.get<std::string>());
            return out;
        };
        out.input.clear();
        for (const auto& [name, value] : input->items()) {
            // A button is a plain list, an axis has two sides.
            if (value.is_object())
                out.input.push_back({name, names(value.value("positive", json())), names(value.value("negative", json()))});
            else
                out.input.push_back({name, names(value), {}});
        }
    }
    return true;
} catch (const json::exception& e) {
    error = (dir / "project.json").string() + ": " + e.what();
    return false;
}

bool Project::saveSettings(std::string& error) const {
    std::string text;
    readFile(dir / "project.json", text);
    auto j = nlohmann::ordered_json::parse(text, nullptr, false);
    if (!j.is_object()) {
        error = "project.json is not readable";
        return false;
    }
    j["gravity"] = nlohmann::ordered_json::array();
    for (int i = 0; i < 3; ++i) j["gravity"].push_back(std::round(double(gravity[i]) * 1000) / 1000);
    if (!j["window"].is_object()) j["window"] = nlohmann::ordered_json::object();
    j["window"]["width"] = width;
    j["window"]["height"] = height;
    j["window"]["fullscreen"] = fullscreen;
    auto& actions = j["input"] = nlohmann::ordered_json::object();
    for (const auto& action : input) {
        if (action.negative.empty()) actions[action.name] = action.positive;
        else actions[action.name] = {{"positive", action.positive}, {"negative", action.negative}};
    }
    return vke::writeFileAtomic(dir / "project.json", j.dump(2) + "\n", error);
}

std::vector<std::string> Project::docTopics(const fs::path& folder) {
    std::vector<std::string> topics;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec))
        if (entry.path().extension() == ".md") topics.push_back(entry.path().stem().string());
    std::sort(topics.begin(), topics.end());
    return topics;
}

std::vector<ProjectTemplate> Project::listTemplates(const fs::path& templatesRoot) {
    std::vector<ProjectTemplate> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(templatesRoot, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string text;
        if (!readFile(entry.path() / "template.json", text)) continue;
        json j = json::parse(text, nullptr, /*allow_exceptions=*/false);
        if (!j.is_object()) continue;

        Project project;
        std::string error;
        if (!Project::load(entry.path(), project, error)) continue;
        ProjectTemplate t;
        t.is2D = project.is2D;
        t.dir = entry.path();
        t.title = j.value("title", entry.path().filename().string());
        t.description = j.value("description", "");
        t.order = j.value("order", 100);
        out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](const ProjectTemplate& a, const ProjectTemplate& b) {
        return a.order != b.order ? a.order < b.order : a.title < b.title;
    });
    return out;
}

bool Project::scaffold(const fs::path& dir, const std::string& name,
                       const fs::path& templateDir, std::string& error) {
    if (fs::exists(dir / "project.json")) {
        error = dir.string() + " already contains a project";
        return false;
    }
    std::error_code ec;
    if (!fs::is_directory(templateDir, ec)) {
        error = "missing project template " + templateDir.string();
        return false;
    }

    if (fs::exists(dir) && !fs::is_empty(dir, ec)) {
        error = "New project requires an empty directory: " + dir.string();
        return false;
    }
    // Guarantee the standard layout even for templates that omit a folder.
    for (const char* sub : {"", "scenes", "scripts", "tests", "prefabs", "assets", "art/source", ".vke"}) {
        fs::create_directories(dir / sub, ec);
        if (ec) {
            error = "cannot create " + (dir / sub).string() + ": " + ec.message();
            return false;
        }
    }

    for (const auto& entry : fs::recursive_directory_iterator(templateDir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const fs::path rel = entry.path().lexically_relative(templateDir);
        if (rel == "template.json") continue; // manifest, not project content
        if (*rel.begin() == ".vke") continue; // build output of the template itself

        fs::path dst = dir / rel;
        // Stored undotted so template folders don't gitignore the engine repo.
        if (dst.filename() == "gitignore") dst = dst.parent_path() / ".gitignore";

        fs::create_directories(dst.parent_path(), ec);
        std::string content;
        if (!readFile(entry.path(), content)) {
            error = "cannot read template file " + entry.path().string();
            return false;
        }
        if (rel == "project.json")
            replaceAll(content, "\"{{NAME}}\"", json(name).dump());
        else if (rel.extension() == ".md" || rel.extension() == ".cpp")
            replaceAll(content, "{{NAME}}", name);
        if (!writeFile(dst, content)) {
            error = "cannot write " + dst.string();
            return false;
        }
    }
    if (ec) {
        error = "Cannot read project template: " + ec.message();
        return false;
    }
    const fs::path docs = templateDir.parent_path().parent_path().parent_path() / "docs";
    for (const auto* file : {"AGENTS.md", "CLAUDE.md", "GAME.md", "ENGINE_REQUESTS.md", "art/STYLE.md"}) {
        if (fs::exists(dir / file)) continue;
        std::string text;
        if (std::string_view(file) == "AGENTS.md") {
            if (!readFile(docs / "ProjectAgents.md", text)) {
                error = "Missing engine project instructions in " + docs.string();
                return false;
            }
            std::string topics;
            for (const auto& topic : docTopics(docs / "topics")) topics += (topics.empty() ? "" : ", ") + topic;
            replaceAll(text, "{{NAME}}", name);
            replaceAll(text, "{{TOPICS}}", topics);
            replaceAll(text, "{{TOOL}}", toolPath(dir, docs.parent_path().parent_path()));
        } else if (std::string_view(file) == "CLAUDE.md") text = "@AGENTS.md\n";
        else if (std::string_view(file) == "GAME.md")
            text = "# " + name + "\n\nDescribe the player's goal, controls, levels and how to prove a win here.\n";
        else if (std::string_view(file) == "art/STYLE.md")
            text = "# Art direction\n\nKeep originals in source/. Record palette, pixel size, outlines, lighting and approved examples here.\n";
        else text = "# Engine requests\n\nFor each gap record the need, workaround and proposed engine change.\n";
        if (!vke::writeFileAtomic(dir / file, text, error)) return false;
    }
    return true;
}

bool buildShaders(const fs::path& projectRoot, std::string& log) try {
    auto quoted = [](const fs::path& path) {
        std::string result = "'";
        for (char c : path.string()) result += c == '\'' ? std::string("'\\''") : std::string(1, c);
        return result + "'";
    };
    // Compile beside each source and replace the old binary only on success.
    // Rebuilding on changed include files is also needed for #include users.
    std::vector<fs::path> sources;
    fs::file_time_type includeTime = fs::file_time_type::min();
    const auto root = fs::absolute(projectRoot);
    for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
        const auto& file = it->path();
        if (it->is_symlink()) continue;
        if (it->is_directory()) {
            if (file.filename().string().starts_with('.') || file.filename() == "build" ||
                file == root / "art") it.disable_recursion_pending();
            continue;
        }
        if (file.extension() == ".glsl") includeTime = std::max(includeTime, it->last_write_time());
        if (file.extension() == ".vert" || file.extension() == ".frag") sources.push_back(file);
    }
    std::sort(sources.begin(), sources.end());
    bool ok = true;
    static std::atomic_uint sequence = 0;
    for (const auto& source : sources) {
        fs::path target = source.string() + ".spv";
        if (fs::is_regular_file(target) &&
            fs::last_write_time(target) >= std::max(fs::last_write_time(source), includeTime)) continue;
        const auto fresh = target.parent_path() / ("." + target.filename().string() + "." +
                                                  std::to_string(::getpid()) + "." + std::to_string(sequence++));
        const auto cmd = "LC_ALL=C glslangValidator -V -I" + quoted(vke::assetPath("shaders")) + " " + quoted(source) + " -o " + quoted(fresh) + " 2>&1";
        std::array<char, 2048> buffer;
        FILE* pipe = popen(cmd.c_str(), "r");
        if (!pipe) {
            log += "Could not run glslangValidator\n";
            return false;
        }
        std::string output;
        while (fgets(buffer.data(), buffer.size(), pipe)) output += buffer.data();
        if (pclose(pipe) != 0) {
            log += output;
            std::error_code ec;
            fs::remove(fresh, ec);
            ok = false;
        } else {
            if (output.find("WARNING:") != std::string::npos) log += output;
            fs::rename(fresh, target);
        }
    }
    return ok;
} catch (const std::exception& e) {
    log += std::string(e.what()) + "\n";
    return false;
}
