#include "Project.hpp"

#include <vke/File.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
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

} // namespace

bool Project::load(const fs::path& dir, Project& out, std::string& error) {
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

    if (j.contains("postProcess")) {
        const json& pp = j["postProcess"];
        out.postVert = pp.value("vert", "");
        out.postFrag = pp.value("frag", "");
        out.hasPostProcess = !out.postVert.empty() && !out.postFrag.empty();
        out.postStrength = pp.value("strength", 1.0f);
        if (pp.contains("params") && pp["params"].is_array() && pp["params"].size() >= 4)
            out.postParams = {pp["params"][0].get<float>(), pp["params"][1].get<float>(),
                              pp["params"][2].get<float>(), pp["params"][3].get<float>()};
    }

    if (j.contains("shaders"))
        for (const json& s : j["shaders"])
            out.shaders.push_back({s.value("name", ""), s.value("vert", ""), s.value("frag", "")});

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
    j["window"] = {{"width", width}, {"height", height}, {"fullscreen", fullscreen}};
    auto& actions = j["input"] = nlohmann::ordered_json::object();
    for (const auto& action : input) {
        if (action.negative.empty()) actions[action.name] = action.positive;
        else actions[action.name] = {{"positive", action.positive}, {"negative", action.negative}};
    }
    return vke::writeFileAtomic(dir / "project.json", j.dump(2) + "\n", error);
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

    // Guarantee the standard layout even for templates that omit a folder.
    for (const char* sub : {"", "scenes", "scripts", "assets", ".vke"}) {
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
        replaceAll(content, "{{NAME}}", name);
        if (!writeFile(dst, content)) {
            error = "cannot write " + dst.string();
            return false;
        }
    }
    return true;
}
