#include "Project.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

#ifndef VKE_EDITOR_TEMPLATE_DIR
#define VKE_EDITOR_TEMPLATE_DIR ""
#endif

namespace {

bool readFile(const fs::path& path, std::string& out) {
    std::ifstream in(path);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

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

    return true;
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
