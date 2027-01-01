#include "vke/Assets.hpp"

#include "SceneJson.hpp"
#include "vke/File.hpp"
#include "vke/Schema.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace vke {

namespace fs = std::filesystem;
using namespace scenejson;

namespace {

std::string clean(const fs::path& path) {
    std::string text = path.lexically_normal().generic_string();
    if (text.ends_with('/')) text.pop_back();
    return text;
}

bool within(const std::string& path, const std::string& root) {
    return path == root || (path.starts_with(root) && path[root.size()] == '/');
}

struct Rename {
    std::string from, to;

    std::string operator()(const std::string& path) const {
        const std::string normal = clean(path);
        return within(normal, from) ? to + normal.substr(from.size()) : path;
    }
};

// Script properties are plain strings. One that equals the old path is a
// reference to it; anything else is left alone.
void renameScriptProps(json& root, const Rename& rename) {
    auto props = [&](json& e) {
        if (!e.is_object() || !e.contains("scripts")) return;
        auto update = [&](json& script) {
            if (script.is_object() && script.contains("props") && script["props"].is_object())
                for (json& value : script["props"])
                    if (value.is_string()) value = rename(value.get<std::string>());
        };
        for (json& script : e["scripts"]) update(script);
        if (e["scripts"].contains("append"))
            for (json& script : e["scripts"]["append"]) update(script);
    };
    for (json& e : root["entities"]) {
        props(e);
        if (e.is_object() && e.contains("overrides"))
            for (json& patch : e["overrides"]) props(patch);
    }
}

template <typename Visit>
void forEachFile(const fs::path& project, Visit&& visit) {
    std::error_code ec;
    fs::recursive_directory_iterator it(project, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->path().filename().string().starts_with('.')) { // .vke, .git
            if (it->is_directory(ec)) it.disable_recursion_pending();
        } else if (it->is_directory(ec)) {
            // Another project, such as a packaged copy of this one.
            if (fs::exists(it->path() / "project.json", ec)) it.disable_recursion_pending();
        } else if (it->is_regular_file(ec))
            visit(it->path());
    }
}

template <typename Visit>
void forEachDocument(const fs::path& project, Visit&& visit) {
    forEachFile(project, [&](const fs::path& file) {
        const auto kind = assetKind(file);
        std::string text;
        if ((kind == AssetKind::Scene || kind == AssetKind::Prefab) && readFile(file, text)) visit(file, text);
    });
}

// project.json keeps the order its author wrote.
std::string renameSettings(const std::string& text, const Rename& rename) {
    auto root = nlohmann::ordered_json::parse(text, nullptr, false);
    if (!root.is_object()) return text;
    bool changed = false;
    auto path = [&](auto& holder, const char* key) {
        if (!holder.is_object() || !holder.contains(key) || !holder[key].is_string()) return;
        const auto old = holder[key].template get<std::string>();
        const auto next = rename(old);
        if (next == old) return;
        holder[key] = next;
        changed = true;
    };
    path(root, "mainScene");
    if (root.contains("postProcess"))
        for (const char* key : {"vert", "frag"}) path(root["postProcess"], key);
    if (root.contains("shaders") && root["shaders"].is_array())
        for (auto& shader : root["shaders"])
            for (const char* key : {"vert", "frag"}) path(shader, key);
    return changed ? root.dump(2) + "\n" : text;
}

std::string renameIn(const std::string& text, const Rename& rename) {
    json root = json::parse(text, nullptr, false);
    if (!root.is_object() || !root.contains("entities") || !root["entities"].is_array()) return text;
    const json before = root;
    forEachAssetPath(root, rename);
    renameScriptProps(root, rename);
    return root == before ? text : formatScene(root);
}

} // namespace

AssetKind assetKind(const fs::path& path) {
    std::string e = path.extension().string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" || e == ".tga") return AssetKind::Image;
    if (e == ".obj" || e == ".glb") return AssetKind::Model; // what Renderer3D loads
    if (e == ".wav" || e == ".mp3" || e == ".flac") return AssetKind::Audio;
    if (e == ".prefab") return AssetKind::Prefab;
    if (e == ".scene") return AssetKind::Scene;
    if (e == ".cpp") return AssetKind::Script;
    return AssetKind::Other;
}

std::string renameReferences(const std::string& document, const fs::path& from, const fs::path& to) {
    return renameIn(document, {clean(from), clean(to)});
}

std::vector<fs::path> renameProjectReferences(const fs::path& project, const fs::path& from, const fs::path& to,
                                              std::vector<std::string>& problems) {
    const Rename rename{clean(from), clean(to)};
    std::vector<fs::path> changed;
    auto update = [&](const fs::path& file, const std::string& before, const std::string& after) {
        if (after == before) return;
        std::string error;
        if (writeFileAtomic(file, after, error)) changed.push_back(file.lexically_relative(project));
        else problems.push_back(file.lexically_relative(project).generic_string() + " still refers to " +
                                rename.from + ": " + error);
    };
    forEachDocument(project, [&](const fs::path& file, const std::string& text) {
        update(file, text, renameIn(text, rename));
    });
    if (std::string text; readFile(project / "project.json", text))
        update(project / "project.json", text, renameSettings(text, rename));
    forEachFile(project, [&](const fs::path& file) {
        std::string text;
        if (assetKind(file) == AssetKind::Script && readFile(file, text) &&
            text.find('"' + rename.from) != std::string::npos)
            problems.push_back(file.lexically_relative(project).generic_string() + " still mentions " + rename.from);
    });
    std::sort(changed.begin(), changed.end());
    return changed;
}

std::vector<fs::path> filesUsing(const fs::path& project, const fs::path& asset) {
    std::vector<fs::path> out;
    const std::string wanted = clean(asset);
    forEachDocument(project, [&](const fs::path& file, const std::string& text) {
        json root = json::parse(text, nullptr, false);
        bool used = false;
        forEachAssetPath(root, [&](const std::string& path) {
            used |= within(clean(path), wanted);
            return path;
        });
        // Something inside a folder that goes away with it does not count.
        const auto rel = file.lexically_relative(project);
        if (used && !within(clean(rel), wanted)) out.push_back(rel);
    });
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<MissingAsset> missingAssets(const fs::path& project,
                                        const std::function<bool(const std::string&)>& exists) {
    std::vector<MissingAsset> out;
    forEachDocument(project, [&](const fs::path& file, const std::string& text) {
        std::set<std::string> missing;
        json root = json::parse(text, nullptr, false);
        forEachAssetPath(root, [&](const std::string& path) {
            if (!exists(path)) missing.insert(path);
            return path;
        });
        for (const auto& path : missing) out.push_back({file.lexically_relative(project), path});
    });
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return std::tie(a.file, a.path) < std::tie(b.file, b.path);
    });
    return out;
}

std::vector<std::string> listAssets(const fs::path& project, AssetKind kind) {
    std::vector<std::string> out;
    forEachFile(project, [&](const fs::path& file) {
        if (assetKind(file) == kind) out.push_back(file.lexically_relative(project).generic_string());
    });
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace vke
