#include "vke/ProjectCheck.hpp"

#include "SceneJson.hpp"
#include "SchemaData.hpp"
#include "vke/Assets.hpp"
#include "vke/File.hpp"
#include "vke/Input.hpp"
#include "vke/Paths.hpp"
#include "vke/Scene.hpp"
#include "vke/SceneSerializer.hpp"
#include "vke/Schema.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <regex>
#include <set>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace vke {
namespace fs = std::filesystem;
using namespace scenejson;

namespace {

using Names = std::vector<std::string>;

std::string text(const json& obj, const std::string& key, const std::string& fallback = "") {
    auto field = obj.find(key);
    return field != obj.end() && field->is_string() ? field->get<std::string>() : fallback;
}

std::string sub(const std::string& path, const std::string& key) {
    return path + (json::json_pointer() / key).to_string();
}

Names keys(const json& j) {
    Names out;
    for (auto it = j.begin(); it != j.end(); ++it) out.push_back(it.key());
    return out;
}

// A short spelling correction is more useful than listing every component.
std::string suggest(const std::string& name, const Names& candidates, const std::string& fallback) {
    if (name.empty() || name.size() > 128) return fallback;
    std::string best = fallback;
    size_t distance = std::max<size_t>(2, name.size() / 2) + 1;
    std::vector<size_t> previous(name.size() + 1), row(name.size() + 1);
    for (const std::string& word : candidates) {
        if (word.size() > 128) continue;
        std::iota(previous.begin(), previous.end(), 0);
        for (size_t i = 0; i < word.size(); ++i) {
            row[0] = i + 1;
            for (size_t j = 0; j < name.size(); ++j)
                row[j + 1] = std::min({previous[j + 1] + 1, row[j] + 1,
                                       previous[j] + (word[i] != name[j])});
            row.swap(previous);
        }
        if (previous.back() < distance) {
            distance = previous.back();
            best = word;
        }
    }
    return best;
}

bool number(const json& value) {
    return value.is_number() && std::abs(value.get<double>()) <= std::numeric_limits<float>::max();
}

bool matches(const json& value, const std::string& type) {
    if (type == "float") return number(value);
    if (type == "int")
        return value.is_number_integer() && value.get<double>() >= std::numeric_limits<int>::min() &&
               value.get<double>() <= std::numeric_limits<int>::max();
    if (type == "bool") return value.is_boolean();
    if (type == "string" || type == "enum") return value.is_string();
    if (type == "entity" || type == "EntityRef") {
        const auto id = text(value, "entity");
        return value.is_object() && value.size() == 1 && (idFrom(id) || id == idText(0));
    }
    if (type == "vec2" || type == "vec3" || type == "vec4")
        return value.is_array() && value.size() == size_t(type.back() - '0') &&
               std::all_of(value.begin(), value.end(), number);
    if (type == "string[]")
        return value.is_array() && std::all_of(value.begin(), value.end(), [](const json& v) { return v.is_string(); });
    if (type == "object" || type == "map") return value.is_object();
    if (type == "array") return value.is_array();
    return false;
}

bool regular(const fs::path& file) {
    std::error_code ec;
    return fs::is_regular_file(file, ec);
}

struct Prefab {
    json data = json::array();
    uint64_t root = 0;
    std::string error;
};

struct Check {
    Check(const fs::path& root, const json& classes) : project(root), scripts(classes) {}

    fs::path project, file;
    const json& scripts;
    json issues = json::array(), entity = nullptr;
    Names shaders = {"basic", "tiled"}, skinnedShaders = {"skinned"};
    std::unordered_set<uint64_t> ids;
    std::map<uint64_t, uint64_t> parents;
    std::unordered_set<uint64_t> rigs; // entities with an animated model
    std::map<std::string, Prefab> prefabs;
    std::set<std::string> multiplayerScripts; // checked already
    bool structureOnly = false, flat = false;

    void error(const std::string& code, const std::string& path, const std::string& message,
               const std::string& suggestion) {
        json issue = {{"severity", "error"}, {"code", code}, {"file", file.generic_string()},
                      {"path", path}, {"message", message}, {"suggestion", suggestion}};
        if (!entity.is_null()) issue["entity"] = entity;
        issues.push_back(std::move(issue));
    }

    void warning(const std::string& code, const std::string& path, const std::string& message,
                 const std::string& suggestion) {
        error(code, path, message, suggestion);
        issues.back()["severity"] = "warning";
    }

    json parse(const fs::path& relative) {
        file = relative;
        entity = nullptr;
        std::string contents;
        if (!insideProject(project, relative) || !readFile(project / relative, contents)) {
            error("missing-file", "", "Cannot read " + relative.generic_string(), "Restore the project file.");
            return nullptr;
        }
        std::vector<std::set<std::string>> names;
        try {
            return json::parse(contents, [&](int depth, json::parse_event_t event, json& value) {
                if (depth > 256) throw std::runtime_error("JSON nesting exceeds 256 levels");
                if (event == json::parse_event_t::object_start) names.emplace_back();
                if (event == json::parse_event_t::object_end) names.pop_back();
                if (event == json::parse_event_t::key && !names.back().insert(value.get<std::string>()).second)
                    error("duplicate-field", "", "Duplicate key " + value.dump(), "Keep a single value for this key.");
                return true;
            });
        } catch (const std::exception& e) {
            error("invalid-json", "", e.what(), "Correct the JSON syntax.");
            return nullptr;
        }
    }

    bool type(const json& value, const std::string& expected, const std::string& path,
              const std::string& suggestion = "") {
        if (matches(value, expected)) return true;
        error("wrong-type", path, "Expected " + expected + ", got " + value.type_name(),
              suggestion.empty() ? "Supply a value of type " + expected + "." : suggestion);
        return false;
    }

    bool known(const std::string& key, const Names& names, const std::string& at, const std::string& label) {
        if (std::find(names.begin(), names.end(), key) != names.end()) return true;
        error("unknown-field", sub(at, key), label + " has no field '" + key + "'",
              suggest(key, names, "Remove this field."));
        return false;
    }

    bool exists(const std::string& path) const {
        return insideProject(project, path) && (regular(project / path) || regular(assetPath(path)));
    }

    void asset(const std::string& source, const std::string& kind, const std::string& at) {
        if (structureOnly || source.empty()) return;
        std::string value = source;
        if (kind == "mesh") {
            if (source == "primitive:cube" || source == "primitive:sphere" || source == "primitive:plane") return;
            if (!source.starts_with("model:")) {
                error("invalid-mesh", at, "Unknown mesh source '" + source + "'",
                      "Use primitive:cube, primitive:sphere, primitive:plane or model:<file>.");
                return;
            }
            value = source.substr(6);
        }
        if (!exists(value)) {
            error("missing-asset", at, "Cannot find " + value, "Restore the file or specify a project-relative path.");
            return;
        }
        const AssetKind actual = assetKind(value);
        if ((kind == "mesh" && actual != AssetKind::Model) ||
            (kind == "skinned" && fs::path(value).extension() != ".glb") ||
            (kind == "image" && actual != AssetKind::Image) || (kind == "audio" && actual != AssetKind::Audio))
            error("wrong-asset", at, "Unsupported " + kind + " file " + value, "Choose a compatible " + kind + " file.");
    }

    void reference(const json& value, const std::string& at) {
        if (structureOnly) return;
        const auto id = idFrom(value["entity"]);
        if (id && !ids.contains(id))
            error("missing-entity", at, "No entity has id " + idText(id), "Choose an existing id or " + idText(0) + ".");
    }

    void fields(const json& object, const json& specs, const std::string& at, const std::string& label) {
        if (!type(object, "object", at)) return;
        for (const auto& [key, value] : object.items()) {
            const std::string path = sub(at, key);
            auto it = specs.find(key);
            if (it == specs.end()) {
                known(key, keys(specs), at, label);
                continue;
            }
            const json& spec = *it;
            const std::string expected = text(spec, "type");
            const auto fix = spec.contains("default") ? "Example: " + spec["default"].dump() : "";
            if (!type(value, expected, path, fix)) continue;
            if (spec.contains("choices")) {
                const auto options = spec["choices"].get<Names>();
                if (std::find(options.begin(), options.end(), value.get_ref<const std::string&>()) == options.end())
                    error("unknown-value", path, value.dump() + " is not a valid " + key,
                          suggest(value.get<std::string>(), options, "Choose one of " + spec["choices"].dump() + "."));
            }
            if (spec.contains("min") || spec.contains("max")) {
                auto bounds = [&](const json& v, const std::string& where) {
                    if (spec.contains("min") && v < spec["min"])
                        error("out-of-range", where, key + " is below its minimum", "Use at least " + spec["min"].dump() + ".");
                    if (spec.contains("max") && v > spec["max"])
                        error("out-of-range", where, key + " exceeds its maximum", "Use at most " + spec["max"].dump() + ".");
                };
                if (value.is_array()) {
                    for (size_t i = 0; i < value.size(); ++i) bounds(value[i], path + "/" + std::to_string(i));
                } else bounds(value, path);
            }
            if (spec.contains("asset")) asset(value.get<std::string>(), spec["asset"], path);
            if (expected == "entity" || expected == "EntityRef") reference(value, path);
            if (expected == "object" && spec.contains("fields")) fields(value, spec["fields"], path, key);
            if (expected == "array" && spec.contains("fields")) {
                float last = 0;
                for (const auto& [index, entry] : value.items()) {
                    const auto where = sub(path, index);
                    fields(entry, spec["fields"], where, key + " entry");
                    if (!entry.is_object() || key != "lods") continue;
                    if (text(entry, "mesh").empty())
                        error("missing-mesh", where + "/mesh", "A level of detail needs a mesh.", "Choose a primitive or model.");
                    if (!entry.contains("distance") || !entry["distance"].is_number() || entry["distance"] <= last)
                        error("invalid-distance", where + "/distance", "LOD distances must increase.", "Use a positive distance greater than the preceding level.");
                    else last = entry["distance"].get<float>();
                }
            }
            if (expected == "map") {
                for (const auto& [name, entry] : value.items())
                    fields(entry, spec["fields"], sub(path, name), key + " entry");
            }
        }
    }

    void slots(const json& list, const std::string& path) {
        if (!type(list, "array", path)) return;
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& slot = list[i];
            const std::string at = path + "/" + std::to_string(i);
            if (!type(slot, "object", at)) continue;
            for (auto it = slot.begin(); it != slot.end(); ++it) known(it.key(), {"type", "props"}, at, "script");
            const auto name = text(slot, "type");
            if (name.empty()) {
                error("missing-script", at + "/type", "A script needs a class name.", "Supply a nonempty string.");
                continue;
            }
            const auto desc = scripts.find(name);
            if (!scripts.is_null() && desc == scripts.end())
                error("unknown-script", at + "/type", "Unknown script '" + name + "'",
                      suggest(name, keys(scripts), "Register " + name + " with VKE_SCRIPT or choose a known class."));
            if (!slot.contains("props")) continue;
            const auto& props = slot["props"];
            if (desc != scripts.end() && desc->contains("fields")) {
                fields(props, (*desc)["fields"], at + "/props", name);
            } else if (type(props, "object", at + "/props")) {
                for (const auto& [prop, value] : props.items()) {
                    const auto where = sub(at + "/props", prop);
                    if (matches(value, "entity")) reference(value, where);
                    else if (!number(value) && !value.is_boolean() && !value.is_string() && !matches(value, "vec3"))
                        error("wrong-type", where, "Unsupported script property.",
                              "Use a number, boolean, string, three numbers or an entity reference.");
                }
            }
        }
    }

    void relationship(const std::string& key, const json& c, const std::string& at) {
        if (key == "camera" && number(c.value("near", json(.1))) && number(c.value("far", json(500))) &&
            c.value("near", json(.1)) >= c.value("far", json(500)))
            error("invalid-range", at + "/far", "Far plane is no farther than the near plane.", "Use far > near.");
        if (key == "light" && text(c, "type") == "spot" && number(c.value("innerAngle", json(12))) &&
            number(c.value("outerAngle", json(25))) && c.value("innerAngle", json(12)) > c.value("outerAngle", json(25)))
            error("invalid-range", at + "/outerAngle", "Inner cone exceeds outer cone.", "Increase outerAngle.");
        if (key == "skinnedMesh" && c.value("states", json::object()).is_object()) {
            const auto states = c.value("states", json::object());
            auto known = [&](const std::string& name, const std::string& where) {
                if (!name.empty() && !states.contains(name))
                    error("unknown-state", where, "No animation state named '" + name + "'",
                          suggest(name, keys(states), "Add it to states or choose one of the existing names."));
            };
            known(text(c, "state"), at + "/state");
            for (const auto& [name, entry] : states.items())
                if (entry.is_object()) known(text(entry, "next"), sub(at + "/states", name) + "/next");
        }
        if ((key == "meshRenderer" || key == "skinnedMesh") && !structureOnly && c.contains("material")) {
            const auto& material = c["material"];
            if (!material.contains("shader") || !material["shader"].is_string()) return;
            const auto shader = text(material, "shader");
            const Names choices = key == "skinnedMesh" ? skinnedShaders : shaders;
            if (std::find(choices.begin(), choices.end(), shader) == choices.end())
                error("unknown-shader", at + "/material/shader", "Unknown shader '" + shader + "'",
                      suggest(shader, choices, "Use " + choices.front() + " or register the shader."));
        }
        if (key == "follow" && c.contains("min") && c.contains("max") &&
            matches(c["min"], "vec2") && matches(c["max"], "vec2") &&
            (c["min"][0] > c["max"][0] || c["min"][1] > c["max"][1]))
            error("invalid-range", at + "/max", "Camera limits are inverted.", "Use max >= min on both axes.");
        if (key == "animation") {
            auto integer = [](const json& obj, const char* name, int fallback = 1) -> int64_t {
                return obj.contains(name) && matches(obj[name], "int") ? obj[name].get<int>() : fallback;
            };
            const int64_t total = integer(c, "columns") * integer(c, "rows");
            const auto clips = c.value("clips", json::object());
            if (!clips.is_object()) return;
            const auto clip = text(c, "clip");
            if (!clip.empty() && !clips.contains(clip))
                error("unknown-clip", at + "/clip", "No animation named '" + clip + "'",
                      suggest(clip, keys(clips), "Define the clip or choose one of the existing names."));
            for (const auto& [name, entry] : clips.items()) {
                if (!entry.is_object()) continue;
                if (name.empty()) error("missing-name", at + "/clips", "Clip has no name.", "Give it a name.");
                if (integer(entry, "first", 0) + integer(entry, "count") > total)
                    error("invalid-clip", sub(at + "/clips", name), "Clip extends beyond the sprite sheet.",
                          "Keep first + count <= columns * rows.");
            }
        }
        if (key == "tilemap") {
            const auto legend = c.value("legend", json::object());
            if (!legend.is_object()) return;
            for (auto it = legend.begin(); it != legend.end(); ++it) {
                const auto& symbol = it.key();
                if (symbol.size() != 1 || symbol[0] < ' ' || symbol[0] > '~')
                    error("invalid-symbol", sub(at + "/legend", symbol), "Invalid tile symbol.",
                          "Use a single printable ASCII character.");
                auto whole = [&](const char* name, int fallback) -> int64_t {
                    return it->is_object() && it->contains(name) && matches((*it)[name], "int") ? (*it)[name].get<int>() : fallback;
                };
                if (whole("frame", 0) >= std::max<int64_t>(whole("columns", 1) * whole("rows", 1), 1))
                    error("invalid-frame", sub(at + "/legend", symbol) + "/frame", "The frame is beyond the sprite sheet.",
                          "Keep frame < columns * rows of this tile.");
            }
            if (!c.contains("rows") || !matches(c["rows"], "string[]")) return;
            std::set<char> missing;
            for (size_t i = 0; i < c["rows"].size(); ++i) {
                const auto& row = c["rows"][i].get_ref<const std::string&>();
                const auto rowPath = at + "/rows/" + std::to_string(i);
                if (row.size() != c["rows"][0].get_ref<const std::string&>().size())
                    error("invalid-row", rowPath, "Rows have different lengths.", "Pad the row with spaces.");
                for (char ch : row) {
                    const std::string symbol(1, ch);
                    if (ch < ' ' || ch > '~') {
                        error("invalid-symbol", rowPath, "Invalid tile symbol.", "Use printable ASCII.");
                        break;
                    }
                    if (ch != ' ' && ch != '.' && !legend.contains(symbol) && missing.insert(ch).second)
                        error("unknown-tile", rowPath, "Unknown tile '" + symbol + "'", "Add the symbol to legend.");
                }
            }
        }
    }

    void components(const json& item, const std::string& at) {
        const auto &schema = componentSchema(), &own = entitySchema();
        for (const auto& [key, value] : item.items()) {
            const auto path = sub(at, key);
            if (key == "id" || key == "parent") continue; // checked with the hierarchy
            if (own.contains(key)) {
                type(value, own[key]["type"], path);
            } else if (key == "scripts") {
                slots(value, path);
            } else if (!schema.contains(key)) {
                Names known = keys(schema);
                for (const auto& name : keys(own)) known.push_back(name);
                error("unknown-component", path, "Unknown component '" + key + "'",
                      suggest(key, known, "Remove the component or see vke schema."));
            } else if (type(value, "object", path)) {
                fields(value, schema[key]["fields"], path, key);
                relationship(key, value, path);
                if (key == "rigidBody" && value.value("tumble", json(false)) == true &&
                    (flat || item.contains("character") || value.value("kinematic", json(false)) == true ||
                     (item.contains("collider") && text(item["collider"], "shape") == "mesh")))
                    error("invalid-tumble", path + "/tumble", "Tumbling requires a dynamic 3D prop.",
                          "Use a box, sphere, cylinder or capsule without character or kinematic, or disable tumble.");
                if (key == "attach" && !structureOnly && !rigs.contains(idFrom(text(item, "parent"))))
                    error("no-bones", path, "The parent of this entity has no animated model to attach to.",
                          "Make it a child of the entity with the skinnedMesh.");
                if (flat && key == "collider" && text(value, "shape") == "cylinder")
                    error("invalid-cylinder", path + "/shape", "Cylinder colliders require 3D.", "Use a box or circle in 2D.");
                if (key == "collider" && text(value, "shape") == "mesh") {
                    auto source = text(value, "mesh");
                    if (source.empty() && item.contains("meshRenderer")) source = text(item["meshRenderer"], "mesh");
                    if (!source.starts_with("model:") && !structureOnly)
                        error("invalid-mesh", path + "/mesh", "A mesh collider needs a model.",
                              "Use model:<file>. For primitives, choose shape box or sphere.");
                }
            }
        }
    }

    void identify(const json& e) {
        entity = {{"id", text(e, "id")}, {"name", text(e, "name", text(e, "prefab", "Entity"))}};
    }

    void inspectPrefab(const json& item, bool index) {
        const auto path = text(item, "prefab");
        const auto instance = idFrom(item["id"]);
        if (index) {
            for (auto it = item.begin(); it != item.end(); ++it)
                known(it.key(), {"id", "parent", "prefab", "overrides", "removed"}, "", "prefab instance");
            if (item.contains("overrides")) type(item["overrides"], "object", "/overrides");
            if (item.contains("removed")) type(item["removed"], "array", "/removed");
            if (path.empty() || assetKind(path) != AssetKind::Prefab || !insideProject(project, path)) {
                error("invalid-prefab", "/prefab", "Invalid prefab path.", "Use a project-relative .prefab path.");
                return;
            }
            auto [entry, fresh] = prefabs.try_emplace(path);
            Prefab& prefab = entry->second;
            if (fresh) {
                Scene scene;
                SceneSerializer io(scene, project);
                if (io.loadFromFile(project / path, prefab.error)) {
                    size_t roots = 0;
                    for (const auto& e : scene.entities()) {
                        prefab.data.push_back(entityData(*e));
                        if (!e->parent()) {
                            ++roots;
                            prefab.root = e->uuid();
                        }
                    }
                    if (roots != 1) prefab.error = path + " needs a single root.";
                    for (const auto& warning : io.warnings())
                        if (warning.starts_with("Missing prefab: ")) prefab.error = warning.substr(16);
                }
            }
            if (!prefab.error.empty()) {
                error("missing-prefab", "/prefab", prefab.error, "Restore the referenced prefab file.");
                return;
            }
        }
        auto it = prefabs.find(path);
        if (it == prefabs.end() || !it->second.error.empty()) return;
        const auto& prefab = it->second;
        const auto mapping = instanceIds(prefab.data, prefab.root, instance);
        if (index) {
            std::unordered_set<uint64_t> removed;
            if (item.contains("removed") && item["removed"].is_array()) {
                size_t i = 0;
                for (const json& id : item["removed"]) {
                    const auto source = idFrom(id);
                    if (!mapping.contains(source) || source == prefab.root)
                        error("invalid-removal", "/removed/" + std::to_string(i),
                              "Invalid prefab member.", "Choose an existing non-root member.");
                    removed.insert(source);
                    ++i;
                }
            }
            std::map<uint64_t, uint64_t> hierarchy;
            for (const json& m : prefab.data) hierarchy[idFrom(m["id"])] = idFrom(text(m, "parent"));
            for (const auto& [source, parent] : hierarchy) {
                if (source == prefab.root) continue;
                bool gone = false;
                for (auto up = source; up && !gone; up = hierarchy.at(up)) gone = removed.contains(up);
                if (gone) continue;
                if (!ids.insert(mapping.at(source)).second)
                    error("duplicate-id", "/id", "Prefab child id is already in use.", "Choose a unique instance id.");
                if (parent) parents[mapping.at(source)] = mapping.at(parent);
            }
            for (json member : prefab.data) {
                const auto source = text(member, "id");
                const auto patches = item.value("overrides", json::object());
                if (patches.is_object() && patches.contains(source) && patches[source].is_object()) patchEntity(member, patches[source]);
                if (member.contains("skinnedMesh")) rigs.insert(mapping.at(idFrom(source)));
            }
            return;
        }

        if (!item.contains("overrides") || !item["overrides"].is_object()) return;
        auto members = prefab.data;
        remapIds(members, mapping);
        for (const auto& [key, patch] : item["overrides"].items()) {
            const auto at = sub("/overrides", key);
            const uint64_t source = idFrom(key);
            if (!mapping.contains(source) || key != idText(source)) {
                error("invalid-override", at, "Unknown prefab member " + key, "Use the member's 16-digit prefab id.");
                continue;
            }
            if (!type(patch, "object", at)) continue;
            auto member = std::find_if(members.begin(), members.end(), [&](const json& m) {
                return idFrom(m["id"]) == mapping.at(source);
            });
            if (member == members.end()) continue;
            if (patch.contains("id") || patch.contains("parent"))
                error("invalid-override", at, "Prefab identities and parents cannot be overridden.", "Unpack before reparenting.");
            patchEntity(*member, patch, [&](const std::string& idx) {
                error("invalid-override", sub(at + "/scripts", idx), "Invalid script slot override.",
                      "Patch an existing slot, give the next slot a type, or use an append array.");
            });
            components(*member, at);
        }
    }

    void document(const fs::path& path, json root) {
        file = path;
        entity = nullptr;
        ids.clear();
        parents.clear();
        rigs.clear();
        if (!type(root, "object", "")) return;
        for (auto it = root.begin(); it != root.end(); ++it) known(it.key(), {"version", "entities"}, "", "scene");
        if (!root.contains("entities") || !root["entities"].is_array()) {
            error("missing-entities", "/entities", "Missing entities array.", "Add an entities array.");
            return;
        }
        const bool current = root.contains("version") && root["version"] == kVersion;
        json entries = json::array();
        for (size_t i = 0; i < root["entities"].size(); ++i) {
            const auto& e = root["entities"][i];
            entity = nullptr;
            if (!type(e, "object", "/entities/" + std::to_string(i))) continue;
            identify(e);
            if ((current || e.contains("id")) && !idFrom(text(e, "id")))
                error("invalid-id", "/id", "Missing or malformed entity id.", "Use a unique nonzero 16-digit hex id.");
            entries.push_back(e);
        }
        entity = nullptr;
        root["entities"] = std::move(entries);
        std::string reason;
        if (!migrate(root, reason)) {
            error("invalid-version", "/version", reason, "Use version 1 or 2.");
            return;
        }
        size_t roots = 0;
        for (const auto& e : root["entities"]) {
            identify(e);
            const auto id = idFrom(e["id"]);
            if (!ids.insert(id).second)
                error("duplicate-id", "/id", "Duplicate id " + idText(id), "Choose a unique id and update references.");
            if (e.contains("parent")) parents[id] = idFrom(e["parent"]);
            else ++roots;
            if (e.contains("skinnedMesh")) rigs.insert(id);
            if (!structureOnly && e.contains("prefab")) inspectPrefab(e, true);
        }
        entity = nullptr;
        if (assetKind(file) == AssetKind::Prefab && roots != 1)
            error("prefab-roots", "/entities", "A prefab needs one root.", "Parent the other entities to the root.");
        for (const auto& e : root["entities"]) {
            identify(e);
            if (e.contains("parent")) {
                auto parent = idFrom(e["parent"]);
                if (!structureOnly && !ids.contains(parent))
                    error("invalid-parent", "/parent", "Parent is missing.", "Choose an existing id or remove parent.");
                std::unordered_set<uint64_t> path;
                while (parent && parents.contains(parent)) {
                    if (!path.insert(parent).second) {
                        error("parent-cycle", "/parent", "Cycle in the hierarchy.", "Remove the cyclic parent link.");
                        break;
                    }
                    parent = parents.at(parent);
                }
            }
            if (e.contains("prefab")) {
                if (!structureOnly) inspectPrefab(e, false);
            } else components(e, "");
        }
        entity = nullptr;
        if (scripts.is_object() && !structureOnly) multiplayer(root["entities"]);
    }

    // Every computer runs the scripts of a networked entity, but only its owner
    // may decide. Reports the first line that forgets to ask who that is.
    void authority(const std::string& name) {
        const auto desc = scripts.find(name);
        if (desc == scripts.end() || !multiplayerScripts.insert(name).second) return;
        const fs::path source = project / text(*desc, "file");
        std::string code;
        if (!readFile(source, code)) return;
        static const std::regex decides(
            R"(input\(\)\s*\.|\bkeyDown\(|\bmouseButtonDown\(|->velocity\s*[-+*]?=|)"
            R"(\btransform\(\)\.(position|rotation)(\.[xyz])?\s*[-+*]?=[^=]|destroyEntity\(entity\(\))");
        std::istringstream lines(code);
        int number = 0, found = 0;
        for (std::string line; std::getline(lines, line);) {
            ++number;
            line = line.substr(0, line.find("//"));
            if (line.find("mine()") != std::string::npos) return;
            if (!found && std::regex_search(line, decides)) found = number;
        }
        if (!found) return;
        const auto scene = std::exchange(file, fs::absolute(source).lexically_normal().lexically_relative(
                                                   fs::absolute(project).lexically_normal()));
        warning("no-authority", "", name + " controls a networked entity on every player's computer.",
                "Start with: if (!mine()) return; Use request() to ask the owner. See vke docs multiplayer.");
        issues.back()["line"] = found;
        file = scene;
    }

    void multiplayer(const json& entities) {
        std::map<uint64_t, const json*> byId;
        for (const auto& e : entities) byId[idFrom(e["id"])] = &e;
        for (const auto& e : entities) {
            identify(e);
            bool networked = e.contains("network"), above = false;
            for (auto id = idFrom(text(e, "parent")); id && byId.contains(id) && !above;
                 id = idFrom(text(*byId[id], "parent"))) above = byId[id]->contains("network");
            if (networked && e.contains("parent") && assetKind(file) == AssetKind::Prefab)
                warning("network-part", "/network", "Only the top entity of a prefab can be networked.",
                        "Move the network component there. The rest of the prefab follows it.");
            if (!e.contains("scripts") || !e["scripts"].is_array()) continue;
            for (const auto& slot : e["scripts"]) {
                const auto name = slot.is_object() ? text(slot, "type") : "";
                const auto desc = scripts.find(name);
                if (desc == scripts.end()) continue;
                if (networked || above) {
                    authority(name);
                    continue;
                }
                const json fields = desc->value("fields", json::object());
                for (const auto& [field, spec] : fields.items()) {
                    if (!spec.value("sync", false)) continue;
                    warning("not-networked", "/scripts", name + "." + field + " is marked VKE_SYNC, but this entity is not networked.",
                            "Add \"network\": {} to it, or to the top entity of its prefab.");
                    break;
                }
            }
        }
        entity = nullptr;
    }

    void bindings(const json& list, const std::string& at) {
        if (!type(list, "array", at)) return;
        const auto& names = Input::bindings();
        for (size_t i = 0; i < list.size(); ++i) {
            const std::string path = at + "/" + std::to_string(i);
            if (!type(list[i], "string", path)) continue;
            const auto binding = list[i].get<std::string>();
            if (std::find(names.begin(), names.end(), binding) == names.end())
                error("unknown-binding", path, "Unknown input binding '" + binding + "'",
                      suggest(binding, names, "Use a keyboard, mouse or gamepad binding."));
        }
    }

    void shader(const json& pair, const std::string& at, bool post) {
        if (!type(pair, "object", at)) return;
        for (const auto& [key, value] : pair.items()) {
            if (key == "vert" || key == "frag") continue;
            if (post) {
                if (known(key, {"vert", "frag", "strength", "params", "data"}, at, "postProcess"))
                    type(value, key == "strength" ? "float" : key == "data" ? "bool" : "vec4", sub(at, key));
                if (key == "data" && value == true && flat)
                    error("invalid-filter", sub(at, key), "Material data requires 3D.", "Remove postProcess.data.");
            } else if (known(key, {"name", "vert", "frag", "skinned"}, at, "shader") && key == "skinned")
                type(value, "bool", sub(at, key));
        }
        if (!post) {
            const auto name = text(pair, "name");
            Names& names = pair.value("skinned", json(false)) == true ? skinnedShaders : shaders;
            if (name.empty())
                error("missing-name", at + "/name", "Shader has no name.", "Choose a unique shader name.");
            else if (std::find(names.begin(), names.end(), name) != names.end())
                error("duplicate-shader", at + "/name", "Duplicate shader name.", "Give the shader a unique name.");
            else names.push_back(name);
        }
        for (const std::string stage : {"vert", "frag"}) {
            const std::string path = text(pair, stage);
            const auto where = sub(at, stage);
            const bool compiled = path.ends_with(".spv");
            if (path.empty() || (!compiled && !path.ends_with("." + stage)))
                error("invalid-shader", where, "Invalid " + stage + " shader path.",
                      "Use a ." + stage + " source or compiled .spv file.");
            else if (!exists(path) && !(compiled ? exists(path.substr(0, path.size() - 4)) : exists(path + ".spv")))
                error("missing-asset", where, "Cannot find " + path, "Provide the shader source or its .spv file.");
        }
    }

    void settings(const json& root) {
        file = "project.json";
        if (!type(root, "object", "")) return;
        flat = text(root, "dimension") == "2D";
        for (const auto& [key, value] : root.items()) {
            const auto path = sub("", key);
            if (key == "version") {
                if (!value.is_number_integer() || value != 1)
                    error("invalid-version", path, "Unsupported project format.", "Use project version 1.");
            } else if (key == "name" || key == "mainScene") {
                type(value, "string", path);
            } else if (key == "dimension") {
                if (value != "2D" && value != "3D")
                    error("invalid-dimension", path, "Unsupported project dimension.", "Use 2D or 3D.");
            } else if (key == "gravity") {
                type(value, "vec3", path);
            } else if (key == "window") {
                if (!type(value, "object", path)) continue;
                for (const auto& [name, setting] : value.items()) {
                    if (!known(name, {"width", "height", "fullscreen"}, path, key)) continue;
                    if (name == "fullscreen") type(setting, "bool", sub(path, name));
                    else if (type(setting, "int", sub(path, name)) && (setting < 160 || setting > 16384))
                        error("out-of-range", sub(path, name), "Invalid window size.", "Use 160 to 16384 pixels.");
                }
            } else if (key == "input") {
                if (!type(value, "object", path)) continue;
                for (const auto& [action, list] : value.items()) {
                    const auto at = sub(path, action);
                    if (action.empty()) error("missing-name", path, "Input has no name.", "Supply an action name.");
                    if (list.is_object()) {
                        if (list.empty()) error("empty-axis", at, "Input axis has no bindings.", "Add a positive or negative list.");
                        for (const auto& [side, names] : list.items())
                            if (known(side, {"positive", "negative"}, at, "axis")) bindings(names, sub(at, side));
                    } else bindings(list, at);
                }
            } else if (key == "shaders") {
                if (type(value, "array", path))
                    for (size_t i = 0; i < value.size(); ++i) shader(value[i], path + "/" + std::to_string(i), false);
            } else if (key == "postProcess") {
                shader(value, path, true);
            } else known(key, {"version", "name", "dimension", "mainScene", "gravity", "window", "input",
                               "shaders", "postProcess"}, "", "project");
        }
        const std::string main = text(root, "mainScene", "scenes/main.scene");
        if (!insideProject(project, main) || !regular(project / main) || assetKind(main) != AssetKind::Scene)
            error("missing-scene", "/mainScene", "Cannot open the main scene '" + main + "'.",
                  "Set mainScene to a project-relative .scene file.");
    }
};
} // namespace

json checkProject(const fs::path& project, const json& scripts) {
    Check check(project, scripts);
    const auto settings = check.parse("project.json");
    if (check.issues.empty() || !settings.is_null()) check.settings(settings);
    for (auto kind : {AssetKind::Scene, AssetKind::Prefab}) {
        for (const auto& file : listAssets(project, kind)) {
            const auto before = check.issues.size();
            auto document = check.parse(file);
            if (document.is_null() && before != check.issues.size()) continue;
            check.document(file, std::move(document));
        }
    }
    return std::move(check.issues);
}

json checkScene(const fs::path& project, const fs::path& file, const json& document, const json& scripts) {
    Check check(project, scripts);
    std::string contents;
    if (readFile(project / "project.json", contents)) {
        auto settings = json::parse(contents, nullptr, false);
        if (settings.is_object()) check.settings(settings);
        check.issues.clear(); // the caller wants only diagnostics for this document
    }
    check.document(file, document);
    return std::move(check.issues);
}

void scenejson::fieldWarnings(const json& document, std::vector<std::string>& warnings) {
    const json classes = nullptr;
    Check check({}, classes);
    check.structureOnly = true;
    check.document({}, document);
    for (const json& issue : check.issues) {
        const auto name = issue.contains("entity") ? text(issue["entity"], "name") + " " : "";
        warnings.push_back(name + text(issue, "path") + ": " + text(issue, "message") + ". " + text(issue, "suggestion"));
    }
}
} // namespace vke
