#include "vke/SceneEdit.hpp"

#include "../tools/TaskStorage.hpp"
#include "SceneJson.hpp"
#include "SchemaData.hpp"
#include "vke/Assets.hpp"
#include "vke/File.hpp"
#include "vke/ProjectCheck.hpp"
#include "vke/Scene.hpp"
#include "vke/SceneSerializer.hpp"
#include "vke/Schema.hpp"

#include <algorithm>
#include <charconv>
#include <set>
#include <stdexcept>

namespace vke {
namespace fs = std::filesystem;
using namespace scenejson;
namespace {

void require(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

std::string name(const json& item) {
    if (item.contains("name") && item["name"].is_string()) return item["name"].get<std::string>();
    return "Entity";
}

struct Entry {
    json data;
    size_t index; // top-level entity, or the document's instance record
    json inherited = nullptr;
    std::string source;
};

// Work on the document itself. Round-tripping it through the runtime here
// would expand every default and change untouched entities in small diffs.
struct Document {
    fs::path root, file;
    std::string original;
    json data;
    std::vector<Entry> entries;
    std::set<std::string> locked, changed;

    Document(const fs::path& project, fs::path scene) : root(project), file(std::move(scene)) {
        if (file.empty()) {
            std::string text;
            require(readFile(root / "project.json", text), "Missing project.json");
            file = json::parse(text).value("mainScene", "scenes/main.scene");
        }
        const auto kind = assetKind(file);
        require((kind == AssetKind::Scene || kind == AssetKind::Prefab) && insideProject(root, file),
                "Use a project-relative .scene or .prefab path.");
        for (const auto& part : file)
            require(part == "." || !part.native().starts_with('.'), "Cannot edit files in a hidden folder.");
        require(readFile(root / file, original), "Cannot read " + file.generic_string());
        data = json::parse(original);
        std::string reason;
        if (!migrate(data, reason)) throw std::runtime_error(reason);
    }

    void index() {
        entries.clear();
        const json& entities = data.at("entities");
        for (size_t i = 0; i < entities.size(); ++i) {
            const json& e = entities[i];
            if (!e.contains("prefab") || !e["prefab"].is_string()) {
                entries.push_back({e, i, nullptr, {}});
                continue;
            }

            // Resolve members for search and inspection, but write edits as
            // instance overrides. Sibling instances keep following the file.
            const fs::path path = e["prefab"].get<std::string>();
            Scene scene;
            SceneSerializer io(scene, root);
            std::string problem;
            if (!insideProject(root, path) || !io.loadFromFile(root / path, problem)) {
                entries.push_back({e, i, nullptr, {}});
                continue;
            }
            uint64_t base = 0;
            json members = json::array();
            std::set<uint64_t> removed;
            if (e.contains("removed"))
                for (const auto& source : e["removed"]) removed.insert(idFrom(source));
            for (const auto& member : scene.entities()) {
                if (!member->parent()) base = member->uuid();
                members.push_back(entityData(*member));
            }
            const auto mapping = instanceIds(members, base, idFrom(e["id"]));
            remapIds(members, mapping);
            for (size_t n = 0; n < members.size(); ++n) {
                const auto& member = *scene.entities()[n];
                bool gone = false;
                for (const auto* p = &member; p && !gone; p = p->parent()) gone = removed.contains(p->uuid());
                if (gone) continue;
                const auto source = idText(member.uuid());
                auto item = members[n];
                if (e.contains("overrides") && e["overrides"].contains(source) && e["overrides"][source].is_object())
                    patchEntity(item, e["overrides"][source]);
                if (!member.parent() && e.contains("parent")) item["parent"] = e["parent"];
                entries.push_back({std::move(item), i, std::move(members[n]), source});
            }
        }
    }

    const Entry& select(const json& selector) const {
        require(selector.is_string(), "Select by name or hex id.");
        const auto& key = selector.get_ref<const std::string&>();
        const Entry* hit = nullptr;
        const auto id = idFrom(selector);
        for (const auto& e : entries)
            if (id && idFrom(e.data["id"]) == id) {
                require(!hit, "Duplicate id " + key + ".");
                hit = &e;
            }
        if (hit) return *hit;
        for (const auto& e : entries)
            if (name(e.data) == key) {
                require(!hit, "Several entities are named '" + key + "'. Select one by id.");
                hit = &e;
            }
        require(hit, "No entity named or identified by '" + key + "'.");
        return *hit;
    }

    void touch(const json& id) {
        const auto key = idText(idFrom(id));
        require(!locked.contains(key), "Entity " + key + " is locked.");
        changed.insert(key);
    }

    void erase(std::set<uint64_t> doomed) {
        // Any descendant, including a child added in the scene to a prefab
        // member, disappears with its parent. Check every lock before writing.
        bool more;
        do {
            more = false;
            for (const auto& item : entries) {
                const auto& e = item.data;
                if (e.contains("parent") && doomed.contains(idFrom(e["parent"])))
                    more |= doomed.insert(idFrom(e["id"])).second;
            }
        } while (more);
        for (const auto& entry : entries) {
            if (!doomed.contains(idFrom(entry.data["id"]))) continue;
            touch(entry.data["id"]);
            json& record = data["entities"][entry.index];
            if (doomed.contains(idFrom(record["id"]))) continue;
            record["removed"].push_back(entry.source);
            if (record.contains("overrides")) record["overrides"].erase(entry.source);
        }
        auto& all = data["entities"];
        all.erase(std::remove_if(all.begin(), all.end(), [&](const json& e) {
            return doomed.contains(idFrom(e["id"]));
        }), all.end());
    }

    void replace(const Entry& entry, const json& next) {
        const auto& before = entry.data;
        require(next.is_object() && next.contains("id") && next["id"] == before["id"],
                "Entity ids cannot be edited.");
        if (next == before) return;
        touch(before["id"]);
        json& record = data["entities"][entry.index];
        if (entry.inherited.is_null()) {
            record = next;
            return;
        }
        require(next.value("parent", json()) == before.value("parent", json()) && !next.contains("prefab"),
                "Unpack this prefab before changing its hierarchy.");
        auto patch = diffEntity(entry.inherited, next);
        if (!patch.empty()) record["overrides"][entry.source] = std::move(patch);
        else if (record.contains("overrides")) {
            record["overrides"].erase(entry.source);
            if (record["overrides"].empty()) record.erase("overrides");
        }
    }
};

// JSON pointers may create fields, never sparse arrays. In particular do not
// let an accidental large index resize a vector or scripts array.
void setAt(json& obj, const std::string& path, const json& value) {
    if (path == "/scripts/-" && !obj.contains("scripts")) obj["scripts"] = json::array();
    json::json_pointer pointer(path);
    require(!pointer.empty(), "Use a nonempty JSON pointer such as /transform/position.");
    std::vector<std::string> parts;
    while (!pointer.empty()) {
        parts.push_back(pointer.back());
        pointer.pop_back();
    }
    json* current = &obj;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        const bool last = it + 1 == parts.rend();
        if (current->is_object()) {
            if (last && value.is_null()) {
                require(current->erase(*it) != 0, "No such field: " + path);
                return;
            }
            if (!current->contains(*it)) (*current)[*it] = json::object();
            current = &(*current)[*it];
        } else if (current->is_array()) {
            if (last && *it == "-" && !value.is_null()) {
                current->push_back(value);
                return;
            }
            size_t index = 0;
            const auto [end, ec] = std::from_chars(it->data(), it->data() + it->size(), index);
            require(ec == std::errc{} && end == it->data() + it->size() && index < current->size(),
                    "Invalid array index in " + path);
            if (last && value.is_null()) {
                current->erase(index);
                return;
            }
            current = &(*current)[index];
        } else throw std::runtime_error("Expected an object or array in " + path);
    }
    *current = value;
}

void apply(Document& doc, const json& operation) {
    require(operation.is_object(), "Each edit must be an object.");
    if (operation.contains("create")) {
        json added = operation["create"];
        require(operation.size() == 1 && added.is_object(), "Use {create: {name: ...}}.");
        if (!added.contains("id")) added["id"] = idText(Scene::newUuid());
        require(idFrom(added["id"]), "Supply a nonzero hex id or omit id for a fresh one.");
        doc.touch(added["id"]);
        doc.data["entities"].push_back(std::move(added));
        return;
    }
    const bool one = operation.contains("entity"), many = operation.contains("entities");
    require(one != many, "Use either entity or entities to select targets.");
    const json selectors = one ? json::array({operation["entity"]}) : operation["entities"];
    require(selectors.is_array() && !selectors.empty(), "Supply one or more names or ids.");
    const bool remove = operation.size() == 2 && operation.value("delete", json()) == true;
    const bool patch = operation.size() == 2 && operation.contains("patch") && operation["patch"].is_object();
    const bool set = operation.size() == 3 && operation.contains("path") && operation["path"].is_string() &&
                     operation.contains("value");
    require(remove || patch || set, "Supply patch, path and value, or delete:true.");
    doc.index();
    std::set<uint64_t> selected;
    for (const auto& selector : selectors) {
        const auto& entry = doc.select(selector);
        if (!selected.insert(idFrom(entry.data["id"])).second || remove) continue;
        json next = entry.data;
        if (patch) next.merge_patch(operation["patch"]);
        else setAt(next, operation["path"].get<std::string>(), operation["value"]);
        doc.replace(entry, next);
    }
    if (remove) doc.erase(std::move(selected));
}

} // namespace

json sceneQuery(const fs::path& project, const fs::path& scene, const json& selectors) {
    Document doc(project, scene);
    doc.index();
    json entities = json::array();
    auto add = [&](const Entry& entry) {
        const auto& e = entry.data;
        json out = e;
        if (selectors.is_null()) {
            out = {{"name", name(e)}, {"id", e["id"]}, {"components", json::array()}};
            if (e.contains("parent")) out["parent"] = e["parent"];
            for (auto it = e.begin(); it != e.end(); ++it)
                if (!entitySchema().contains(it.key())) out["components"].push_back(it.key());
            if (e.contains("active")) out["active"] = e["active"];
            if (e.contains("transform") && e["transform"].contains("position")) out["position"] = e["transform"]["position"];
        }
        if (!entry.source.empty()) {
            const auto& instance = doc.data["entities"][entry.index];
            out["prefab"] = instance["prefab"];
            out["instance"] = instance["id"];
            out["source"] = entry.source;
        }
        entities.push_back(std::move(out));
    };
    if (selectors.is_null() || (selectors.is_array() && selectors.empty())) {
        for (const auto& entry : doc.entries) add(entry);
    } else if (selectors.is_array()) {
        for (const auto& selector : selectors) add(doc.select(selector));
    } else add(doc.select(selectors));
    return {{"scene", doc.file.generic_string()}, {"entities", std::move(entities)}};
}

json sceneEdit(const fs::path& project, const fs::path& scene, const json& changes,
               const json& scripts, const json& lockedIds) {
    json result = {{"ok", false}, {"entities", json::array()}, {"diagnostics", json::array()}};
    try {
        Document doc(project, scene);
        result["scene"] = doc.file.generic_string();
        for (const auto& id : lockedIds) doc.locked.insert(idText(idFrom(id)));
        if (changes.is_object()) apply(doc, changes);
        else {
            require(changes.is_array() && !changes.empty(), "Provide one edit or a nonempty array of edits.");
            for (const auto& change : changes) apply(doc, change);
        }
        auto issues = checkScene(project, doc.file, doc.data, scripts);
        result["diagnostics"] = issues;
        for (const auto& issue : issues)
            if (issue.value("severity", "") == "error") return result;
        if (!doc.changed.empty()) {
            const auto replacement = formatScene(doc.data);
            const auto prior = tasks::observe(project);
            require(prior.value("ok", false), prior.value("error", "Could not capture history."));
            {
                tasks::detail::Guard guard(project);
                for (const auto& lock : tasks::locks(project, doc.file)) {
                    const auto id = idText(idFrom(lock));
                    require(!doc.changed.contains(id), "Entity " + id + " is locked.");
                }
                std::string current, error;
                require(insideProject(project, doc.file) && readFile(project / doc.file, current) && current == doc.original,
                        "The scene changed on disk. Read it again before editing.");
                if (!writeFileAtomic(project / doc.file, replacement, error)) throw std::runtime_error(error);
            }
            const auto after = tasks::observe(project);
            if (!after.value("ok", false))
                result["diagnostics"].push_back({{"severity", "warning"}, {"code", "history"},
                    {"file", doc.file.generic_string()}, {"path", ""}, {"message", after.value("error", "")},
                    {"suggestion", "Scene saved. Check project history before making further changes."}});
        }
        result["entities"] = doc.changed;
        result["ok"] = true;
    } catch (const std::exception& e) {
        result["diagnostics"].push_back({{"severity", "error"}, {"code", "invalid-edit"},
            {"file", result.value("scene", scene.generic_string())}, {"path", ""}, {"message", e.what()},
            {"suggestion", "Check selectors and the requested changes against vke scene get."}});
    }
    return result;
}

} // namespace vke
