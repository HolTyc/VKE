#include "vke/Schema.hpp"

#include "ComponentFields.hpp"
#include "SceneJson.hpp"
#include "SchemaData.hpp"
#include "vke/Script.hpp"

#include <cxxabi.h>
#include <cstdlib>
#include <typeinfo>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <type_traits>

namespace vke {
using namespace scenejson;
namespace {
using fields::Field;

// Bind unknown data to the entity, not to the loader. Saves, duplication,
// undo, prefab overrides and recovery all use fresh serializer instances.
struct ExtraFields : Component {
    json data = json::object();
    json instance = json::object();
};

// Write the shortest decimal that reads back as the same float.
json number(float value) {
    char text[32];
    const auto end = std::to_chars(text, text + sizeof(text), value).ptr;
    double shortest = value;
    std::from_chars(text, end, shortest);
    return shortest;
}

template <class T>
constexpr bool dictionary = std::is_same_v<T, std::map<std::string, Tile>> ||
                            std::is_same_v<T, std::map<std::string, SpriteClip>> ||
                            std::is_same_v<T, std::map<std::string, AnimationState>> ||
                            std::is_same_v<T, std::map<std::string, BoneOffset>>;
template <class T>
constexpr bool vector = std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3> || std::is_same_v<T, glm::vec4>;

template <class C> json writeFields(C& c, bool compact);
template <class C> void readFields(const json& source, C& c);

template <class T>
json encode(const Field& f, T& value, bool compact) {
    if constexpr (std::is_same_v<T, float>) {
        return number(value);
    } else if constexpr (vector<T>) {
        json out = json::array();
        for (int i = 0; i < value.length(); ++i) out.push_back(number(value[i]));
        return out;
    } else if constexpr (std::is_same_v<T, uint64_t>) {
        return {{"entity", idText(value)}};
    } else if constexpr (std::is_enum_v<T>) {
        const size_t n = static_cast<size_t>(value);
        return n < f.choices.size() ? f.choices[n] : "";
    } else if constexpr (std::is_same_v<T, Material>) {
        return writeFields(value, compact);
    } else if constexpr (std::is_same_v<T, std::vector<MeshLevel>>) {
        json entries = json::array();
        for (auto& level : value) entries.push_back(writeFields(level, compact));
        return entries;
    } else if constexpr (dictionary<T>) {
        json entries = json::object();
        for (auto& [key, entry] : value) entries[key] = writeFields(entry, compact);
        return entries;
    } else {
        return value;
    }
}

template <class T>
const char* typeName() {
    if constexpr (std::is_same_v<T, float>) return "float";
    else if constexpr (std::is_same_v<T, int>) return "int";
    else if constexpr (std::is_same_v<T, bool>) return "bool";
    else if constexpr (std::is_same_v<T, std::string>) return "string";
    else if constexpr (std::is_same_v<T, uint64_t>) return "entity";
    else if constexpr (std::is_same_v<T, glm::vec2>) return "vec2";
    else if constexpr (std::is_same_v<T, glm::vec3>) return "vec3";
    else if constexpr (std::is_same_v<T, glm::vec4>) return "vec4";
    else if constexpr (std::is_same_v<T, Material>) return "object";
    else if constexpr (std::is_enum_v<T>) return "enum";
    else if constexpr (dictionary<T>) return "map";
    else if constexpr (std::is_same_v<T, std::vector<MeshLevel>>) return "array";
    else if constexpr (std::is_same_v<T, std::vector<std::string>>) return "string[]";
    else static_assert(!sizeof(T), "Add a schema type for this field");
}

template <class C>
json describe(C& c) {
    json out = json::object();
    fields::each(c, [&]<class T>(const Field& f, T& value) {
        json spec = {{"type", typeName<T>()}, {"label", f.label}, {"description", f.description},
                     {"unit", f.unit}, {"default", encode(f, value, false)}};
        if (f.min != -fields::unlimited) spec["min"] = number(f.min);
        if (f.max != fields::unlimited) spec["max"] = number(f.max);
        if (f.asset) spec["asset"] = f.asset;
        for (const char* choice : f.choices) spec["choices"].push_back(choice);
        if constexpr (std::is_same_v<T, Material>) spec["fields"] = describe(value);
        if constexpr (std::is_same_v<T, std::vector<MeshLevel>>) {
            MeshLevel item;
            spec["fields"] = describe(item);
        }
        if constexpr (dictionary<T>) {
            typename T::mapped_type item;
            spec["fields"] = describe(item);
        }
        out[f.key] = std::move(spec);
    });
    return out;
}

template <class C>
json writeFields(C& c, bool compact) {
    json out = json::object();
    fields::each(c, [&](const Field& f, auto& value) {
        json encoded = encode(f, value, compact);
        if (compact && f.omitDefault) {
            static const json defaults = [] {
                C c{};
                fields::defaults(c);
                return describe(c);
            }();
            if (encoded == defaults[f.key]["default"]) return;
        }
        out[f.key] = std::move(encoded);
    });
    return out;
}

bool isFloat(const json& j) {
    return j.is_number() && std::abs(j.get<double>()) <= std::numeric_limits<float>::max();
}

bool isInt(const json& j) {
    return j.is_number_integer() && j.get<double>() >= std::numeric_limits<int>::min() &&
           j.get<double>() <= std::numeric_limits<int>::max();
}

template <class T>
void decode(const Field& f, const json& j, T& out) {
    if constexpr (std::is_same_v<T, float>) {
        if (isFloat(j)) out = j.get<float>();
    } else if constexpr (std::is_same_v<T, int>) {
        if (isInt(j)) out = j.get<int>();
    } else if constexpr (std::is_same_v<T, bool>) {
        if (j.is_boolean()) out = j.get<bool>();
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (j.is_string()) out = j.get<std::string>();
    } else if constexpr (std::is_same_v<T, uint64_t>) {
        if (j.contains("entity")) out = idFrom(j["entity"]);
    } else if constexpr (vector<T>) {
        if (!j.is_array() || j.size() != static_cast<size_t>(out.length()) ||
            !std::all_of(j.begin(), j.end(), isFloat)) return;
        for (int i = 0; i < out.length(); ++i) out[i] = j[i].get<float>();
    } else if constexpr (std::is_enum_v<T>) {
        for (size_t i = 0; i < f.choices.size(); ++i)
            if (j == f.choices[i]) out = static_cast<T>(i);
    } else if constexpr (std::is_same_v<T, Material>) {
        if (j.is_object()) readFields(j, out);
    } else if constexpr (std::is_same_v<T, std::vector<MeshLevel>>) {
        if (!j.is_array()) return;
        out.clear();
        for (const auto& entry : j)
            if (entry.is_object()) readFields(entry, out.emplace_back());
    } else if constexpr (dictionary<T>) {
        if (!j.is_object()) return;
        out.clear();
        for (const auto& [key, entry] : j.items())
            if (entry.is_object()) readFields(entry, out[key]);
    } else if constexpr (std::is_same_v<T, std::vector<std::string>>) {
        if (j.is_array() && std::all_of(j.begin(), j.end(), [](const json& v) { return v.is_string(); }))
            out = j.get<std::vector<std::string>>();
    }
}

template <class C>
void readFields(const json& source, C& c) {
    fields::each(c, [&](const Field& f, auto& value) {
        if (const auto it = source.find(f.key); it != source.end()) decode(f, *it, value);
    });
}

// A script has only one vector type, and entity references are tagged.
bool property(const json& j, PropValue& out) {
    if (j.is_boolean()) out = j.get<bool>();
    else if (isInt(j)) out = j.get<int>();
    else if (isFloat(j)) out = j.get<float>();
    else if (j.is_object() && j.size() == 1 && j.contains("entity")) out = EntityRef(idFrom(j["entity"]));
    else if (j.is_string()) out = j.get<std::string>();
    else if (j.is_array() && j.size() == 3 && std::all_of(j.begin(), j.end(), isFloat))
        out = glm::vec3(j[0].get<float>(), j[1].get<float>(), j[2].get<float>());
    else return false;
    return true;
}

json encodeProperty(const PropValue& v) {
    return std::visit([](const auto& value) -> json {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, glm::vec3>)
            return json::array({number(value.x), number(value.y), number(value.z)});
        else if constexpr (std::is_same_v<T, float>) return number(value);
        else if constexpr (std::is_same_v<T, EntityRef>) return {{"entity", idText(value.uuid)}};
        else return value;
    }, v);
}

json unknownFields(const json& source, const json& specs) {
    json out = json::object();
    if (!source.is_object()) return out;
    for (const auto& [key, value] : source.items()) {
        auto spec = specs.find(key);
        if (spec == specs.end()) {
            out[key] = value;
        } else if (value.is_object() && spec->contains("fields")) {
            if (spec->value("type", "") == "map") {
                for (const auto& [name, entry] : value.items())
                    if (json inner = unknownFields(entry, (*spec)["fields"]); !inner.empty())
                        out[key][name] = std::move(inner);
            } else if (json inner = unknownFields(value, (*spec)["fields"]); !inner.empty())
                out[key] = std::move(inner);
        }
    }
    return out;
}

void addUnknown(json& out, const json& extras) {
    for (const auto& [key, value] : extras.items()) {
        if (!out.contains(key)) out[key] = value;
        else if (out[key].is_object() && value.is_object()) addUnknown(out[key], value);
    }
}
} // namespace

static std::string className(const char* mangled) {
    int status = 0;
    char* text = abi::__cxa_demangle(mangled, nullptr, nullptr, &status);
    std::string name = status ? mangled : text;
    std::free(text);
    return name;
}

const json& componentSchema() {
    static const json schema = [] {
        json out = json::object();
        fields::components([&]<class C>(const char* key, const char* title, const char* description) {
            C c{};
            fields::defaults(c);
            out[key] = {{"label", title}, {"class", className(typeid(C).name())}, {"description", description}, {"fields", describe(c)}};
        });
        out["scripts"] = {
            {"type", "array"}, {"label", "Scripts"}, {"description", "C++ behaviours attached to this entity."},
            {"fields", {{"type", {{"type", "string"}, {"description", "Registered C++ class."}}},
                        {"props", {{"type", "object"}, {"description", "Properties from the script schema."}}}}}};
        return out;
    }();
    return schema;
}

const json& entitySchema() {
    static const json schema = {
        {"id", {{"type", "string"}, {"description", "16 hex digits, unique in the file. Never changes."}}},
        {"name", {{"type", "string"}, {"default", "Entity"}, {"description", "Scripts find it with scene().findByName(name)."}}},
        {"parent", {{"type", "string"}, {"description", "Id of the entity it moves with."}}},
        {"active", {{"type", "bool"}, {"default", true},
                    {"description", "False takes it out of the game with everything below it. Scripts use entity().setActive(on)."}}}};
    return schema;
}

void scenejson::readEntity(const json& document, Entity& entity) {
    if (const auto it = document.find("active"); it != document.end() && it->is_boolean()) entity.setActive(it->get<bool>());
    fields::components([&]<class C>(const char* key, const char*, const char*) {
        if (auto it = document.find(key); it != document.end() && it->is_object()) {
            C& c = entity.has<C>() ? *entity.get<C>() : entity.add<C>();
            fields::defaults(c);
            readFields(*it, c);
        }
    });
    json extra = unknownFields(document, componentSchema());
    for (const char* key : {"id", "name", "parent", "scripts"}) extra.erase(key);
    if (document.contains("active") && document["active"].is_boolean()) extra.erase("active");
    if (auto it = document.find("scripts"); it != document.end() && it->is_array() && !it->empty()) {
        auto& scripts = entity.add<ScriptComponent>();
        for (const json& js : *it) {
            if (!js.is_object()) continue;
            ScriptSlot slot;
            if (js.contains("type") && js["type"].is_string()) slot.type = js["type"].get<std::string>();
            json saved = unknownFields(js, componentSchema()["scripts"]["fields"]);
            if (auto props = js.find("props"); props != js.end() && props->is_object()) {
                for (const auto& [name, value] : props->items()) {
                    PropValue p;
                    if (property(value, p)) slot.props.emplace_back(name, std::move(p));
                    else saved["props"][name] = value;
                }
            }
            if (!saved.empty())
                extra["scripts"][std::to_string(scripts.slots.size())] = {{"class", slot.type}, {"extra", saved}};
            scripts.slots.push_back(std::move(slot));
        }
    }
    if (!extra.empty()) entity.add<ExtraFields>().data = std::move(extra);
}

void scenejson::readInstanceExtras(const json& document, Entity& entity) {
    json extra = document;
    for (const char* key : {"id", "parent", "prefab", "overrides", "removed"}) extra.erase(key);
    if (extra.empty()) return;
    if (!entity.has<ExtraFields>()) entity.add<ExtraFields>();
    entity.get<ExtraFields>()->instance = std::move(extra);
}

json scenejson::instanceExtras(const Entity& entity) {
    const auto* extras = entity.get<ExtraFields>();
    return extras ? extras->instance : json::object();
}

json scenejson::entityData(const Entity& entity, bool compact) {
    json out = {{"id", idText(entity.uuid())}, {"name", entity.name}};
    if (entity.parent()) out["parent"] = idText(entity.parent()->uuid());
    if (!entity.activeSelf()) out["active"] = false;
    fields::components([&]<class C>(const char* key, const char*, const char*) {
        if (C* c = entity.get<C>()) out[key] = writeFields(*c, compact);
    });
    const auto* saved = entity.get<ExtraFields>();
    if (const auto* sc = entity.get<ScriptComponent>(); sc && !sc->slots.empty()) {
        auto& scripts = out["scripts"] = json::array();
        for (const auto& slot : sc->slots) {
            json props = json::object();
            for (const auto& [name, value] : slot.props) props[name] = encodeProperty(value);
            json js = {{"type", slot.type}, {"props", std::move(props)}};
            if (saved && saved->data.contains("scripts")) {
                const auto& extras = saved->data["scripts"];
                const std::string index = std::to_string(scripts.size());
                if (extras.contains(index) && extras[index]["class"] == slot.type) addUnknown(js, extras[index]["extra"]);
            }
            scripts.push_back(std::move(js));
        }
    }
    if (saved) {
        for (const auto& [key, value] : saved->data.items()) {
            if (!componentSchema().contains(key)) out[key] = value;
            else if (key != "scripts" && out.contains(key)) addUnknown(out[key], value);
        }
    }
    return out;
}

json inspectEntity(const Entity& entity) { return entityData(entity, false); }

void copyInspectorFields(const Entity& active, const json& before, Entity& dest) {
    const json after = inspectEntity(active);
    fields::components([&]<class C>(const char* key, const char*, const char*) {
        if constexpr (!std::is_same_v<C, Transform>) {
            if (!after.contains(key)) {
                if (before.contains(key)) dest.remove<C>();
                return;
            }
            const bool added = !before.contains(key);
            if (!added && (!dest.has<C>() || before[key] == after[key])) return;
            const auto& source = *active.get<C>();
            const bool fresh = !dest.has<C>();
            auto& target = dest.has<C>() ? *dest.get<C>() : dest.add<C>();
            json edits = json::object();
            for (const auto& [name, value] : after[key].items()) {
                if (!added && before[key].contains(name) && before[key][name] == value) continue;
                if (name == "material" && !added) {
                    for (const auto& [part, data] : value.items())
                        if (before[key][name][part] != data) edits[name][part] = data;
                } else edits[name] = value;
            }
            readFields(edits, target);
            // The active camera was made primary by the Inspector. Do not
            // also make every other selected camera the primary camera.
            if constexpr (std::is_same_v<C, CameraComponent>)
                if (fresh || (edits.contains("primary") && source.primary)) target.primary = false;
            // Shared GPU resources are not in the file format. An unchanged
            // asset on a different entity must keep its own handle.
            if constexpr (std::is_same_v<C, SpriteComponent> || std::is_same_v<C, UIComponent>) {
                if (edits.contains("texture")) target.texture = source.texture;
            } else if constexpr (std::is_same_v<C, TilemapComponent>) {
                if (edits.contains("legend"))
                    for (auto& [symbol, tile] : target.legend) tile.texture = source.legend.at(symbol).texture;
            } else if constexpr (std::is_same_v<C, MeshRendererComponent> || std::is_same_v<C, SkinnedMeshRendererComponent>) {
                if (edits.contains("material") && edits["material"].contains("texture"))
                    target.material.texture = source.material.texture;
                if constexpr (std::is_same_v<C, MeshRendererComponent>) {
                    if (edits.contains("mesh")) target.mesh = source.mesh;
                } else {
                    if (edits.contains("model")) target.model = source.model;
                    if (edits.contains("model") || edits.contains("clip")) target.play(source.clip, true);
                }
            }
        }
    });
}

} // namespace vke
