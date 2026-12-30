#include "vke/SceneSerializer.hpp"

#include "SceneJson.hpp"
#include "vke/File.hpp"
#include "SceneAssets.hpp"
#include "SchemaData.hpp"
#include "vke/Schema.hpp"
#include "vke/Scene.hpp"
#include "vke/Script.hpp"

#include <algorithm>
#include <unordered_set>

namespace vke {

using namespace scenejson;

// The content of a prefab file, normalized so that it compares equal to an
// untouched instance even when the file leaves out default values.
struct PrefabSource {
    json entities;
    uint64_t root = 0;
    // Entities that come from another prefab inside this one, by id.
    std::unordered_map<uint64_t, PrefabLink> nested;
};

namespace {

void read(const json& j, const char* key, std::string& out) {
    if (auto it = j.find(key); it != j.end() && it->is_string()) out = it->get<std::string>();
}

json toJson(const Entity& e, const SceneAssetHooks* assets) {
    json data = entityData(e);
    if (assets) assets->capture(e, data);
    return data;
}

// Prefab entity ids -> uuids inside one instance. The root keeps the uuid the
// scene gave it, so references to the instance do not depend on the file.
IdMap memberIds(const PrefabSource& base, uint64_t instance) {
    return instanceIds(base.entities, base.root, instance);
}

using Members = std::unordered_map<uint64_t, const Entity*>; // by source id

Members membersOf(const std::vector<const Entity*>& entities, uint64_t instance) {
    Members members;
    for (const Entity* e : entities)
        if (const auto* link = e->get<PrefabLink>(); link && link->instance == instance)
            members[link->source] = e;
    return members;
}

json instanceJson(const Entity& root, const Members& members, const SceneAssetHooks* assets) {
    const PrefabLink& link = *root.get<PrefabLink>();
    json out = instanceExtras(root);
    out["id"] = idText(root.uuid());
    out["prefab"] = link.path;
    if (root.parent()) out["parent"] = idText(root.parent()->uuid());

    json base = link.base->entities, patches = json::object(), removed = json::array();
    remapIds(base, memberIds(*link.base, link.instance));
    for (size_t i = 0; i < base.size(); ++i) {
        const json& source = link.base->entities[i]["id"];
        const auto it = members.find(idFrom(source));
        if (it == members.end())
            removed.push_back(source);
        else if (json patch = diffEntity(base[i], toJson(*it->second, assets)); !patch.empty())
            patches[source.get<std::string>()] = std::move(patch);
    }
    if (!patches.empty()) out["overrides"] = std::move(patches);
    if (!removed.empty()) out["removed"] = std::move(removed);
    return out;
}

void withDescendants(const Entity& e, std::unordered_set<const Entity*>& out) {
    out.insert(&e);
    for (const Entity* child : e.children()) withDescendants(*child, out);
}

std::vector<const Entity*> inSceneOrder(Scene& scene, const std::unordered_set<const Entity*>& set) {
    std::vector<const Entity*> out;
    for (const auto& e : scene.entities())
        if (set.contains(e.get())) out.push_back(e.get());
    return out;
}

// Writes the entities of a prefab, those of nested prefabs as instances.
std::string prefabFile(const json& entities, const std::unordered_map<uint64_t, PrefabLink>& nested,
                       const std::filesystem::path& root) {
    Scene file;
    for (const json& e : entities) {
        Entity& entity = file.createEntity(e.value("name", "Entity"), idFrom(e["id"]));
        readEntity(e, entity);
        if (auto it = nested.find(entity.uuid()); it != nested.end()) entity.add<PrefabLink>() = it->second;
    }
    for (const json& e : entities)
        if (const uint64_t parent = idFrom(e.value("parent", json())))
            if (Entity* p = file.findByUuid(parent)) file.setParent(*file.findByUuid(idFrom(e["id"])), p, false);
    return SceneSerializer(file, root).serialize();
}

bool isPlacement(uint64_t source, uint64_t root, const std::string& field) {
    return source == root && (field == "/transform/position" || field == "/transform/rotation");
}

// Clears references that lead out of `entities` and reports how many.
int dropOutsideReferences(json& entities) {
    std::unordered_set<uint64_t> known;
    for (const json& e : entities) known.insert(idFrom(e["id"]));
    int dropped = 0;
    forEachReference(entities, [&](uint64_t& id) {
        if (!id || known.contains(id)) return;
        id = 0;
        ++dropped;
    });
    return dropped;
}

} // namespace

SceneSerializer::SceneSerializer(Scene& scene, std::filesystem::path root) : scene_(scene), root_(std::move(root)) {
    scene_.assetRoot = root_;
}

// --------------------------------------------------------------------- write

std::filesystem::path SceneSerializer::resolve(const std::string& path) const {
    if (assets_) return assets_->resolve(*renderer_, path);
    return root_ / path;
}

// New files go into the project. resolve() would fall back to the engine's own
// assets for a file that does not exist yet.
std::filesystem::path SceneSerializer::destination(const std::string& path) const {
    return root_ / path;
}

std::string SceneSerializer::write(const std::vector<const Entity*>& entities, bool whole) const {
    json out = json::array();
    std::unordered_map<uint64_t, Members> instances;
    for (const Entity* e : entities)
        if (const auto* link = e->get<PrefabLink>(); link && link->base)
            instances[link->instance][link->source] = e;
    for (const Entity* e : entities) {
        const auto* link = e->get<PrefabLink>();
        if (link && !link->base) {
            json original = json::parse(link->unresolved, nullptr, false);
            if (!original.is_object()) continue;
            original["id"] = idText(e->uuid());
            original.erase("parent");
            if (e->parent()) original["parent"] = idText(e->parent()->uuid());
            out.push_back(std::move(original));
            continue;
        }
        if (link) {
            const Members& members = instances[link->instance];
            // Without its root a member is written as an ordinary entity.
            if (const auto root = members.find(link->base->root); root != members.end()) {
                if (root->second == e) out.push_back(instanceJson(*e, members, assets_));
                continue;
            }
        }
        out.push_back(toJson(*e, assets_));
    }
    json document = whole && !scene_.serializedExtras_.empty()
                        ? json::parse(scene_.serializedExtras_) : json::object();
    document["version"] = kVersion;
    document["entities"] = std::move(out);
    return formatScene(document);
}

std::string SceneSerializer::serialize() const {
    std::vector<const Entity*> entities;
    for (const auto& e : scene_.entities())
        if (e->id() != skipEntity) entities.push_back(e.get());
    return write(entities, true);
}

bool SceneSerializer::saveToFile(const std::filesystem::path& path, std::string& error) const {
    return writeFileAtomic(path, serialize(), error);
}

// ---------------------------------------------------------------------- read

std::shared_ptr<const PrefabSource> SceneSerializer::loadPrefab(const std::string& path,
                                                                std::string& error) {
    if (auto it = prefabs_.find(path); it != prefabs_.end()) return it->second;
    if (std::find(nesting_.begin(), nesting_.end(), path) != nesting_.end()) {
        error = path + " contains itself";
        return nullptr;
    }
    std::string text;
    if (!readFile(resolve(path), text)) {
        error = "cannot open " + path;
        return nullptr;
    }
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded()) {
        error = path + " is not valid JSON";
        return nullptr;
    }
    if (!migrate(root, error)) {
        error = path + ": " + error;
        return nullptr;
    }
    // Round-trip through real components to fill in defaults.
    Scene scene;
    scene.is2D = scene_.is2D;
    SceneSerializer reader(scene, root_);
    reader.completeScript = completeScript;
    reader.prefabs_ = prefabs_;
    reader.nesting_ = nesting_;
    reader.nesting_.push_back(path);
    reader.build(root.dump(), scene);
    prefabs_ = std::move(reader.prefabs_);
    warnings_.insert(warnings_.end(), reader.warnings_.begin(), reader.warnings_.end());
    auto source = std::make_shared<PrefabSource>();
    source->entities = json::array();
    int roots = 0;
    for (const auto& e : scene.entities()) {
        if (auto* sc = e->get<ScriptComponent>(); sc && completeScript)
            for (auto& slot : sc->slots) completeScript(slot);
        source->entities.push_back(toJson(*e, nullptr));
        if (const auto* link = e->get<PrefabLink>()) source->nested.emplace(e->uuid(), *link);
        if (e->parent()) continue;
        source->root = e->uuid();
        ++roots;
    }
    if (roots != 1) {
        error = path + " needs exactly one top-level entity";
        return nullptr;
    }
    prefabs_[path] = source;
    return source;
}

std::vector<Entity*> SceneSerializer::build(const std::string& text, Scene& scene) {
    struct Pending {
        Entity* entity;
        uint64_t parent;
    };
    std::vector<Pending> pending;
    std::unordered_map<uint64_t, Entity*> byId; // ids as written in the file
    auto create = [&](const json& e) -> Entity& {
        std::string name = "Entity";
        read(e, "name", name);
        const uint64_t id = idFrom(e.value("id", json()));
        Entity& entity = scene.createEntity(name, id);
        readEntity(e, entity);
        byId.try_emplace(id, &entity);
        pending.push_back({&entity, idFrom(e.value("parent", json()))});
        return entity;
    };

    const json root = json::parse(text);
    for (const json& e : root["entities"]) {
        std::string path;
        read(e, "prefab", path);
        if (path.empty()) {
            create(e);
            continue;
        }
        std::string error;
        const auto base = loadPrefab(path, error);
        if (!base) {
            // Keep the scene's data and show a stand-in, so saving loses nothing.
            warnings_.push_back("Missing prefab: " + error);
            json placeholder = {{"id", e["id"]}, {"name", std::filesystem::path(path).stem().string()}};
            if (e.contains("parent")) placeholder["parent"] = e["parent"];
            Entity& entity = create(placeholder);
            auto& link = entity.add<PrefabLink>();
            link.path = path;
            link.instance = entity.uuid();
            link.unresolved = e.dump();
            continue;
        }

        const uint64_t instance = idFrom(e["id"]);
        const IdMap ids = memberIds(*base, instance);
        std::unordered_set<uint64_t> removed;
        if (e.contains("removed"))
            for (const json& id : e["removed"]) removed.insert(idFrom(id));
        json members = base->entities;
        remapIds(members, ids);
        const json overrides = e.value("overrides", json::object());

        std::unordered_map<uint64_t, uint64_t> parents;
        for (const json& m : base->entities)
            parents[idFrom(m["id"])] = idFrom(m.value("parent", json()));
        for (size_t i = 0; i < members.size(); ++i) {
            const json& sourceId = base->entities[i]["id"];
            const uint64_t source = idFrom(sourceId);
            bool gone = false; // below something this instance removed
            for (uint64_t s = source; s && !gone; s = parents[s]) gone = removed.contains(s);
            if (gone) continue;

            json& member = members[i];
            if (auto it = overrides.find(sourceId.get<std::string>()); it != overrides.end() && it->is_object())
                patchEntity(member, *it);
            if (source == base->root) {
                member.erase("parent");
                if (e.contains("parent")) member["parent"] = e["parent"];
            }
            Entity& added = create(member);
            if (source == base->root) readInstanceExtras(e, added);
            auto& link = added.add<PrefabLink>();
            link.path = path;
            link.instance = instance;
            link.source = source;
            link.base = base;
        }
    }

    std::vector<Entity*> created;
    for (const auto& [entity, parentId] : pending) {
        created.push_back(entity);
        if (!parentId) continue;
        const auto it = byId.find(parentId);
        Entity* parent = it != byId.end() ? it->second : scene.findByUuid(parentId);
        if (!parent || !scene.setParent(*entity, parent, false))
            warnings_.push_back(entity->name + " had an invalid parent and is now at the top level");
    }
    if (assets_)
        for (Entity* e : created) assets_->load(*renderer_, *e, warnings_);
    return created;
}

bool SceneSerializer::deserialize(const std::string& text, std::string& error) {
    warnings_.clear();
    prefabs_.clear(); // files may have changed since the last load
    json root = json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (root.is_discarded()) {
        error = "invalid JSON";
        return false;
    }
    if (!migrate(root, error)) return false;

    Scene next = scene_.successor();
    try {
        fieldWarnings(root, warnings_);
        build(root.dump(), next);
        root.erase("entities");
        root.erase("version");
        if (!root.empty()) next.serializedExtras_ = root.dump();
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
    if (assets_) assets_->waitIdle(*renderer_); // in-flight frames may still reference scene meshes
    scene_ = std::move(next);
    return true;
}

bool SceneSerializer::loadFromFile(const std::filesystem::path& path, std::string& error) {
    std::string text;
    if (!readFile(path, text)) {
        error = "cannot open " + path.string();
        return false;
    }
    return deserialize(text, error);
}

// -------------------------------------------------------------------- copies

std::string SceneSerializer::copy(const std::vector<uint32_t>& ids) const {
    std::unordered_set<const Entity*> set;
    for (uint32_t id : ids)
        if (const Entity* e = scene_.find(id)) withDescendants(*e, set);
    return write(inSceneOrder(scene_, set));
}

std::vector<uint32_t> SceneSerializer::paste(const std::string& text, std::string& error, bool keepIds) {
    warnings_.clear();
    prefabs_.clear();
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded()) {
        error = "invalid JSON";
        return {};
    }
    if (!migrate(root, error)) return {};

    IdMap fresh;
    for (const json& e : root["entities"]) {
        const uint64_t before = idFrom(e["id"]), after = keepIds ? before : Scene::newUuid();
        fresh[before] = after;
        std::string path, ignored;
        read(e, "prefab", path);
        if (path.empty()) continue;
        if (const auto base = loadPrefab(path, ignored)) {
            const IdMap to = memberIds(*base, after);
            for (const auto& [source, member] : memberIds(*base, before)) fresh[member] = to.at(source);
        }
    }
    remapIds(root, fresh);
    std::unordered_set<uint64_t> added;
    for (const auto& [before, after] : fresh) added.insert(after);

    std::vector<uint32_t> top;
    const size_t before = scene_.entities().size();
    try {
        for (Entity* e : build(root.dump(), scene_))
            if (!e->parent() || !added.contains(e->parent()->uuid())) top.push_back(e->id());
    } catch (const std::exception& ex) {
        error = ex.what();
        while (scene_.entities().size() > before) scene_.destroyEntity(scene_.entities().back()->id());
        return {};
    }
    return top;
}

// ------------------------------------------------------------------- prefabs

uint32_t SceneSerializer::instantiate(const std::string& prefabPath, std::string& error) {
    prefabs_.clear();
    if (!loadPrefab(prefabPath, error)) return 0;
    json root = {{"version", kVersion}, {"entities", json::array()}};
    root["entities"].push_back({{"id", idText(Scene::newUuid())}, {"prefab", prefabPath}});
    const auto created = paste(root.dump(), error);
    return created.empty() ? 0 : created.front();
}

std::string SceneSerializer::createPrefab(const Entity& root, const std::string& prefabPath,
                                          std::string& error) {
    if (const auto* link = root.get<PrefabLink>(); link && link->instance != root.uuid()) {
        error = root.name + " is part of another prefab. Unpack that one first.";
        return {};
    }
    std::unordered_set<const Entity*> set;
    withDescendants(root, set);

    json entities = json::array();
    const auto members = inSceneOrder(scene_, set);
    for (const Entity* e : members) {
        entities.push_back(toJson(*e, assets_));
        if (e != &root) continue;
        entities.back().erase("parent");
        entities.back()["transform"]["position"] = json::array({0.0, 0.0, 0.0});
    }
    warnings_.clear();
    if (const int dropped = dropOutsideReferences(entities))
        warnings_.push_back(prefabPath + ": cleared " + std::to_string(dropped) +
                            " reference(s) to entities outside the prefab");

    // Replace the entities with one instance that keeps the root's placement.
    json scene = json::parse(serialize());
    json kept = json::array();
    std::unordered_set<uint64_t> replaced;
    for (const Entity* e : set) replaced.insert(e->uuid());
    for (json& e : scene["entities"]) {
        const uint64_t id = idFrom(e["id"]);
        if (id == root.uuid()) {
            json instance = {{"id", e["id"]}, {"prefab", prefabPath}};
            instance["overrides"][idText(id)]["transform"]["position"] =
                entityData(root)["transform"]["position"];
            if (root.parent()) instance["parent"] = idText(root.parent()->uuid());
            kept.push_back(std::move(instance));
        } else if (!replaced.contains(id))
            kept.push_back(std::move(e));
    }
    scene["entities"] = std::move(kept);
    remapIds(scene, instanceIds(entities, root.uuid(), root.uuid()));

    std::unordered_map<uint64_t, PrefabLink> nested;
    for (const Entity* e : members)
        if (const auto* link = e->get<PrefabLink>()) nested.emplace(e->uuid(), *link);
    if (!writeFileAtomic(destination(prefabPath), prefabFile(entities, nested, root_), error)) return {};
    return formatScene(scene);
}

std::vector<PrefabOverride> SceneSerializer::overrides(const Entity& instance) const {
    std::vector<PrefabOverride> out;
    const auto* link = instance.get<PrefabLink>();
    if (!link || !link->base) return out;
    std::unordered_set<const Entity*> set;
    withDescendants(instance, set);
    const Members members = membersOf(inSceneOrder(scene_, set), link->instance);
    if (!members.contains(link->base->root)) return out;
    const json data = instanceJson(instance, members, assets_);

    std::unordered_map<std::string, std::string> names;
    std::unordered_map<std::string, const json*> base;
    for (const json& e : link->base->entities) {
        names[e["id"]] = e.value("name", "");
        base[e["id"]] = &e;
    }
    if (data.contains("removed"))
        for (const json& id : data["removed"]) out.push_back({idFrom(id), names[id], "", false});
    if (data.contains("overrides"))
        for (const auto& [id, patch] : data["overrides"].items()) {
            const uint64_t source = idFrom(id);
            // Flatten to individual fields. Vectors, references and components
            // the prefab does not have at all stay whole.
            auto visit = [&](auto&& self, const json& value, const json::json_pointer& at) -> void {
                if (value.is_object() && !value.empty() && !value.contains("entity") &&
                    (at.empty() || base[id]->contains(at))) {
                    for (const auto& [key, child] : value.items()) self(self, child, at / key);
                    return;
                }
                const std::string field = at.to_string();
                out.push_back({source, names[id], field, isPlacement(source, link->base->root, field)});
            };
            visit(visit, patch, json::json_pointer());
        }
    return out;
}

std::string SceneSerializer::revert(const Entity& instance, const PrefabOverride& change) const {
    json scene = json::parse(serialize());
    const std::string id = idText(instance.uuid()), source = idText(change.source);
    for (json& e : scene["entities"]) {
        if (e["id"] != id || !e.contains("prefab")) continue;
        if (change.field.empty()) {
            // Restore the entity together with what was removed around it.
            json& removed = e["removed"];
            for (size_t i = removed.size(); i-- > 0;)
                if (removed[i] == source) removed.erase(i);
        } else if (e.contains("overrides") && e["overrides"].contains(source)) {
            json& patch = e["overrides"][source];
            const json::json_pointer at(change.field);
            if (patch.contains(at)) patch[at.parent_pointer()].erase(at.back());
        }
    }
    return formatScene(scene);
}

std::string SceneSerializer::apply(const Entity& instance, std::string& error) {
    const auto* link = instance.get<PrefabLink>();
    if (!link || !link->base) {
        error = "the prefab file is missing";
        return {};
    }
    std::unordered_set<const Entity*> set;
    withDescendants(instance, set);
    const auto family = inSceneOrder(scene_, set);
    const Members members = membersOf(family, link->instance);
    IdMap toSource;
    for (const auto& [source, member] : memberIds(*link->base, link->instance)) toSource[member] = source;

    json entities = json::array();
    for (const json& before : link->base->entities) {
        const uint64_t source = idFrom(before["id"]);
        const auto it = members.find(source);
        if (it == members.end()) continue;
        json e = toJson(*it->second, assets_);
        if (source == link->base->root) {
            e.erase("parent");
            for (const char* key : {"position", "rotation"})
                e["transform"][key] = before["transform"][key];
        }
        entities.push_back(std::move(e));
    }
    auto nested = link->base->nested;
    std::unordered_set<uint64_t> added;
    for (const Entity* e : family) {
        const auto* own = e->get<PrefabLink>();
        if (own && own->instance == link->instance) continue;
        entities.push_back(toJson(*e, assets_));
        added.insert(e->uuid());
        if (own) nested.emplace(e->uuid(), *own);
    }
    remapIds(entities, toSource);
    warnings_.clear();
    if (const int dropped = dropOutsideReferences(entities))
        warnings_.push_back(link->path + ": left out " + std::to_string(dropped) +
                            " reference(s) to entities outside the prefab");
    // The added entities now come from the file, under the ids of members.
    json scene = json::parse(serialize());
    auto& all = scene["entities"];
    all.erase(std::remove_if(all.begin(), all.end(), [&](const json& e) { return added.contains(idFrom(e["id"])); }), all.end());
    IdMap moved;
    for (const auto& [source, member] : instanceIds(entities, link->base->root, link->instance))
        if (added.contains(source)) moved[source] = member;
    remapIds(scene, moved);
    if (!writeFileAtomic(destination(link->path), prefabFile(entities, nested, root_), error)) return {};
    return formatScene(scene);
}

void SceneSerializer::unpack(const Entity& instance) {
    const uint64_t id = instance.uuid();
    for (auto& e : scene_.entities())
        if (auto* link = e->get<PrefabLink>(); link && link->instance == id) e->remove<PrefabLink>();
}

} // namespace vke
