#include "SceneJson.hpp"

#include <charconv>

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

bool sameSlots(const json& a, const json& b) {
    if (!a.is_array() || !b.is_array() || a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].value("type", "") != b[i].value("type", "")) return false;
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
    if (!version.is_number_integer() || version.get<int>() < 1) {
        error = "invalid version";
        return false;
    }
    if (version.get<int>() > kVersion) {
        error = "it was saved by a newer VKE (format " + std::to_string(version.get<int>()) + ")";
        return false;
    }
    size_t index = 0;
    for (json& e : root["entities"]) {
        if (!e.is_object()) {
            error = "entity " + std::to_string(index) + " is not an object";
            return false;
        }
        if (!idFrom(e.value("id", json())))
            e["id"] = idText(mix(hash(e.value("name", "")), index + 1));
        ++index;
    }
    root["version"] = kVersion;
    return true;
}

uint64_t memberId(uint64_t instance, uint64_t source) {
    return mix(instance, source);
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
    if (!sameSlots(before, after)) {
        patch["scripts"] = after;
    } else {
        json slots = json::object();
        for (size_t i = 0; i < after.size(); ++i)
            if (json slot = diff(before[i], after[i]); !slot.empty())
                slots[std::to_string(i)] = std::move(slot);
        if (!slots.empty()) patch["scripts"] = std::move(slots);
    }
    return patch;
}

void patchEntity(json& entity, const json& patch) {
    json rest = patch;
    if (rest.contains("scripts") && rest["scripts"].is_object()) {
        // A slot the prefab no longer has is skipped, like any other stale override.
        json none = json::array();
        json& slots = entity.contains("scripts") ? entity["scripts"] : none;
        for (const auto& [index, slot] : rest["scripts"].items()) {
            size_t i = 0;
            const auto [end, ec] = std::from_chars(index.data(), index.data() + index.size(), i);
            if (ec == std::errc{} && slots.is_array() && i < slots.size()) merge(slots[i], slot);
        }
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
        for (const char* key : {"sprite", "audio"})
            if (e.contains(key)) path(e[key], key[0] == 's' ? "texture" : "clip");
        for (const char* key : {"meshRenderer", "skinnedMesh"}) {
            if (!e.contains(key) || !e[key].is_object()) continue;
            path(e[key], key[0] == 'm' ? "mesh" : "model");
            if (e[key].contains("material")) path(e[key]["material"], "texture");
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
