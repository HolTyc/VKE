#include "SceneJson.hpp"
#include "vke/Schema.hpp"

#include <algorithm>
#include <charconv>
#include <string_view>
#include <unordered_set>

namespace vke::scenejson {

namespace {
uint64_t mix(uint64_t a, uint64_t b) { // splitmix64 over both halves
    uint64_t x = a + 0x9E3779B97F4A7C15ull * (b | 1) + (b >> 1);
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x ? x : 1;
}

uint64_t hash(const std::string& text) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (unsigned char c : text) h = (h ^ c) * 0x100000001B3ull;
    return h;
}

bool samePrefix(const json& a, const json& b) {
    if (!a.is_array() || !b.is_array() || a.size() > b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (!a[i].is_object() || !b[i].is_object() ||
            a[i].value("type", json()) != b[i].value("type", json())) return false;
    return true;
}

json diff(const json& base, const json& current) {
    json patch = json::object();
    for (const auto& [key, value] : current.items()) {
        if (!base.contains(key))
            patch[key] = value;
        else if (value.is_object() && base[key].is_object() && !value.contains("entity")) {
            if (json inner = diff(base[key], value); !inner.empty()) patch[key] = std::move(inner);
        } else if (value != base[key])
            patch[key] = value;
    }
    for (const auto& [key, value] : base.items())
        if (!current.contains(key)) patch[key] = nullptr;
    return patch;
}

void merge(json& target, const json& patch) {
    for (const auto& [key, value] : patch.items()) {
        if (value.is_null())
            target.erase(key);
        else if (value.is_object() && !value.contains("entity") && target.contains(key) &&
                 target[key].is_object())
            merge(target[key], value);
        else
            target[key] = value;
    }
}
} // namespace

std::string idText(uint64_t id) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int i = 15; i >= 0; --i, id >>= 4) text[i] = digits[id & 15];
    return text;
}

uint64_t idFrom(const json& value) {
    if (!value.is_string()) return 0;
    const auto& text = value.get_ref<const std::string&>();
    uint64_t id = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
    return ec == std::errc{} && end == text.data() + text.size() ? id : 0;
}

bool migrate(json& root, std::string& error) {
    if (!root.is_object() || !root.contains("entities") || !root["entities"].is_array()) {
        error = "missing \"entities\" array";
        return false;
    }
    const json version = root.value("version", json(1));
    if (!version.is_number_integer() || version < 1) {
        error = "invalid version";
        return false;
    }
    if (version > kVersion) {
        error = "it was saved by a newer VKE (format " + version.dump() + ")";
        return false;
    }
    std::unordered_set<uint64_t> used;
    for (const json& e : root["entities"])
        if (e.is_object() && e.contains("id")) used.insert(idFrom(e["id"]));
    size_t index = 0;
    for (json& e : root["entities"]) {
        if (!e.is_object()) {
            error = "entity " + std::to_string(index) + " is not an object";
            return false;
        }
        if (!idFrom(e.value("id", json()))) {
            const auto name = e.value("name", json());
            uint64_t id = mix(hash(name.is_string() ? name.get<std::string>() : ""), index + 1);
            while (!used.insert(id).second) id = mix(id, index + 1);
            e["id"] = idText(id);
        }
        ++index;
    }
    root["version"] = kVersion;
    return true;
}

uint64_t memberId(uint64_t instance, uint64_t source) {
    return mix(instance, source);
}

IdMap instanceIds(const json& entities, uint64_t root, uint64_t instance) {
    // Older files use mix(instance, source) for external references. That
    // mapping can collide for adjacent ids. Keep every unambiguous id, and
    // choose a stable replacement for collisions rather than a random uuid.
    std::vector<uint64_t> members;
    for (const json& e : entities)
        if (uint64_t id = idFrom(e["id"]); id != root) members.push_back(id);
    std::sort(members.begin(), members.end());
    IdMap ids{{root, instance}};
    std::unordered_set<uint64_t> used{instance};
    for (uint64_t source : members) {
        uint64_t id = memberId(instance, source);
        while (!used.insert(id).second) id = mix(id, source);
        ids[source] = id;
    }
    return ids;
}

bool insideProject(const std::filesystem::path& project, const std::filesystem::path& relative) {
    namespace fs = std::filesystem;
    if (relative.empty() || relative.is_absolute() ||
        relative.native().find('\0') != std::string::npos) return false;
    for (const auto& part : relative)
        if (part == "..") return false;
    std::error_code ec;
    const auto root = fs::weakly_canonical(project.empty() ? fs::current_path(ec) : project, ec);
    if (ec) return false;
    const auto target = fs::weakly_canonical(root / relative, ec);
    if (ec) return false;
    const auto path = target.lexically_relative(root);
    return !path.empty() && path != "." && *path.begin() != "..";
}

void forEachReference(json& value, const std::function<void(uint64_t&)>& visit) {
    if (value.is_object() && value.size() == 1 && value.contains("entity")) {
        uint64_t id = idFrom(value["entity"]);
        const uint64_t before = id;
        visit(id);
        if (id != before) value["entity"] = idText(id);
    } else if (value.is_structured())
        for (json& child : value) forEachReference(child, visit);
}

void remapIds(json& value, const IdMap& map) {
    auto replace = [&](uint64_t& id) {
        if (auto it = map.find(id); it != map.end()) id = it->second;
    };
    json& entities = value.is_array() ? value : value["entities"];
    for (json& e : entities)
        for (const char* key : {"id", "parent"})
            if (uint64_t id = idFrom(e.value(key, json()))) {
                replace(id);
                e[key] = idText(id);
            }
    forEachReference(entities, replace);
}

json diffEntity(const json& base, const json& current) {
    json a = base, b = current;
    for (json* e : {&a, &b})
        for (const char* key : {"id", "parent"}) e->erase(key);
    const json before = a.value("scripts", json::array()), after = b.value("scripts", json::array());
    a.erase("scripts");
    b.erase("scripts");
    json patch = diff(a, b);
    if (patch.contains("active") && patch["active"].is_null()) patch["active"] = true; // only false is written elsewhere
    if (!samePrefix(before, after)) {
        patch["scripts"] = after;
    } else {
        json slots = json::object();
        for (size_t i = 0; i < before.size(); ++i)
            if (json slot = diff(before[i], after[i]); !slot.empty())
                slots[std::to_string(i)] = std::move(slot);
        if (after.size() > before.size())
            slots["append"] = json(after.begin() + before.size(), after.end());
        if (!slots.empty()) patch["scripts"] = std::move(slots);
    }
    return patch;
}

void patchEntity(json& entity, const json& patch, const std::function<void(const std::string&)>& invalid) {
    json rest = patch;
    if (rest.contains("scripts") && rest["scripts"].is_object()) {
        const auto& changes = rest["scripts"];
        auto slots = entity.value("scripts", json::array());
        const size_t inherited = slots.size();
        for (const auto& [index, slot] : changes.items()) {
            if (index == "append" && slot.is_array()) continue;
            size_t i = 0;
            const auto [end, ec] = std::from_chars(index.data(), index.data() + index.size(), i);
            if (ec == std::errc{} && end == index.data() + index.size() && index == std::to_string(i) &&
                slots.is_array() && slot.is_object()) {
                if (i < inherited && slots[i].is_object()) {
                    merge(slots[i], slot);
                    continue;
                }
                if (i == inherited && slot.contains("type") && !changes.contains("append")) {
                    slots.push_back(slot);
                    continue;
                }
            }
            if (invalid) invalid(index);
        }
        // Save additions separately so new slots in the prefab still propagate.
        if (slots.is_array() && changes.contains("append") && changes["append"].is_array())
            for (const auto& slot : changes["append"]) slots.push_back(slot);
        if (!slots.empty()) entity["scripts"] = std::move(slots);
        rest.erase("scripts");
    }
    merge(entity, rest);
}

void forEachAssetPath(json& root, const std::function<std::string(const std::string&)>& visit) {
    auto path = [&](json& holder, const char* key) {
        if (!holder.is_object() || !holder.contains(key) || !holder[key].is_string()) return;
        std::string value = holder[key].get<std::string>(), prefix;
        if (value.starts_with("model:")) prefix = "model:";
        else if (value.starts_with("primitive:") || value.empty()) return;
        std::string next = visit(value.substr(prefix.size()));
        if (next != value.substr(prefix.size())) holder[key] = prefix + next;
    };
    auto components = [&](json& e) {
        path(e, "prefab");
        for (const char* key : {"sprite", "ui", "audio"})
            if (e.contains(key)) path(e[key], key[0] == 'a' ? "clip" : "texture");
        if (e.contains("collider")) path(e["collider"], "mesh");
        if (e.contains("tilemap") && e["tilemap"].is_object() && e["tilemap"].contains("legend") && e["tilemap"]["legend"].is_object())
            for (json& tile : e["tilemap"]["legend"]) path(tile, "texture");
        for (const char* key : {"meshRenderer", "skinnedMesh"}) {
            if (!e.contains(key) || !e[key].is_object()) continue;
            path(e[key], key[0] == 'm' ? "mesh" : "model");
            if (e[key].contains("material")) path(e[key]["material"], "texture");
            if (e[key].contains("lods") && e[key]["lods"].is_array())
                for (auto& level : e[key]["lods"]) path(level, "mesh");
        }
    };
    if (!root.is_object() || !root.contains("entities")) return;
    for (json& e : root["entities"]) {
        if (!e.is_object()) continue;
        components(e);
        if (e.contains("overrides"))
            for (json& patch : e["overrides"])
                if (patch.is_object()) components(patch);
    }
}

} // namespace vke::scenejson

namespace vke {
namespace {
using nlohmann::json;

void appendValue(std::string& out, const json& j, size_t depth) {
    if (!j.is_structured() || j.empty()) {
        out += j.dump();
        return;
    }
    if (j.is_array() && j.size() <= 16 &&
        std::all_of(j.begin(), j.end(), [](const json& v) { return !v.is_structured(); })) {
        std::string line = "[";
        for (const json& v : j) {
            if (line.size() > 1) line += ", ";
            line += v.dump();
        }
        if (line.size() <= 96) {
            out += line;
            out += ']';
            return;
        }
    }

    // Keep the most useful keys at the start. nlohmann::json orders the
    // remaining keys lexically, even for newly introduced components.
    constexpr std::string_view first[] = {
        "version", "entities", "id", "name", "parent", "active", "prefab", "transform",
        "position", "rotation", "scale", "type", "props"
    };
    bool comma = false;
    auto newline = [&] {
        if (comma) out += ',';
        comma = true;
        out += '\n';
        out.append((depth + 1) * 2, ' ');
    };
    if (j.is_object()) {
        out += '{';
        auto item = [&](std::string_view key, const json& value) {
            newline();
            out += json(key).dump();
            out += ": ";
            appendValue(out, value, depth + 1);
        };
        for (const auto key : first)
            if (auto it = j.find(key); it != j.end()) item(key, *it);
        for (const auto& [key, value] : j.items())
            if (std::find(std::begin(first), std::end(first), key) == std::end(first)) item(key, value);
    } else {
        out += '[';
        for (const json& value : j) {
            newline();
            appendValue(out, value, depth + 1);
        }
    }
    out += '\n';
    out.append(depth * 2, ' ');
    out += j.is_object() ? '}' : ']';
}
} // namespace

std::string formatScene(const json& document) {
    std::string out;
    appendValue(out, document, 0);
    return out;
}

} // namespace vke
