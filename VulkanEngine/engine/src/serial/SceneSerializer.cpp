#include "vke/SceneSerializer.hpp"

#include "SceneJson.hpp"
#include "vke/File.hpp"
#include "vke/Renderer3D.hpp"
#include "vke/Scene.hpp"
#include "vke/Script.hpp"

#include <charconv>
#include <unordered_set>

namespace vke {

using namespace scenejson;

// The content of a prefab file, normalized so that it compares equal to an
// untouched instance even when the file leaves out default values.
struct PrefabSource {
    json entities;
    uint64_t root = 0;
};

namespace {

// Write the shortest decimal that reads back as the same float: 0.1 instead
// of 0.10000000149011612. Hand-written and saved values then compare equal.
json num(float value) {
    char text[32];
    const auto end = std::to_chars(text, text + sizeof(text), value).ptr;
    double shortest = value;
    std::from_chars(text, end, shortest);
    return shortest;
}

template <int N>
json toJson(const glm::vec<N, float>& v) {
    json out = json::array();
    for (int i = 0; i < N; ++i) out.push_back(num(v[i]));
    return out;
}

// Readers fall back to a default instead of throwing on odd values.
void read(const json& j, const char* key, float& out) {
    if (auto it = j.find(key); it != j.end() && it->is_number()) out = it->get<float>();
}
void read(const json& j, const char* key, int& out) {
    if (auto it = j.find(key); it != j.end() && it->is_number()) out = it->get<int>();
}
void read(const json& j, const char* key, bool& out) {
    if (auto it = j.find(key); it != j.end() && it->is_boolean()) out = it->get<bool>();
}
void read(const json& j, const char* key, std::string& out) {
    if (auto it = j.find(key); it != j.end() && it->is_string()) out = it->get<std::string>();
}
template <int N>
void read(const json& j, const char* key, glm::vec<N, float>& out) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() < N) return;
    for (int i = 0; i < N; ++i)
        if (!(*it)[i].is_number()) return;
    for (int i = 0; i < N; ++i) out[i] = (*it)[i].get<float>();
}

constexpr const char* lightTypes[] = {"directional", "point", "spot"};
constexpr const char* colliderShapes[] = {"box", "sphere"};
constexpr const char* visibilities[] = {"everywhere", "mainView", "portalViews"};

template <typename E, size_t N>
void readEnum(const json& j, const char* key, const char* const (&names)[N], E& out) {
    std::string name;
    read(j, key, name);
    for (size_t i = 0; i < N; ++i)
        if (name == names[i]) out = static_cast<E>(i);
}

json toJson(const Material& m) {
    json out = {{"albedo", toJson(m.albedo)},
                {"shininess", num(m.shininess)},
                {"specular", num(m.specular)},
                {"shader", m.shader}};
    if (!m.texturePath.empty()) out["texture"] = m.texturePath;
    if (m.uvScale != 1.0f) out["uvScale"] = num(m.uvScale);
    return out;
}

void read(const json& j, Material& m) {
    if (!j.is_object()) return;
    read(j, "albedo", m.albedo);
    read(j, "shininess", m.shininess);
    read(j, "specular", m.specular);
    read(j, "shader", m.shader);
    read(j, "texture", m.texturePath);
    read(j, "uvScale", m.uvScale);
}

json propToJson(const PropValue& v) {
    return std::visit(
        [](const auto& value) -> json {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, glm::vec3>) return toJson<3>(value);
            else if constexpr (std::is_same_v<T, float>) return num(value);
            else if constexpr (std::is_same_v<T, EntityRef>) return {{"entity", idText(value.uuid)}};
            else return value;
        },
        v);
}

// JSON carries no PropType, so decode by JSON type; ScriptHost::applyProps
// later drops values whose type no longer matches the script member.
PropValue propFromJson(const json& j) {
    if (j.is_boolean()) return j.get<bool>();
    if (j.is_number_integer()) return j.get<int>();
    if (j.is_number()) return j.get<float>();
    if (j.is_object()) return EntityRef(idFrom(j.value("entity", json())));
    if (j.is_string()) return j.get<std::string>();
    glm::vec3 v{0.0f};
    read(json::object({{"v", j}}), "v", v);
    return v;
}

json toJson(const Entity& e, bool is2D) {
    json out;
    out["id"] = idText(e.uuid());
    if (e.parent()) out["parent"] = idText(e.parent()->uuid());
    out["name"] = e.name;

    const Transform& t = e.transform();
    out["transform"] = {{"position", toJson(t.position)},
                        {"rotation", toJson(t.rotation)},
                        {"scale", toJson(t.scale)}};

    if (const auto* cam = e.get<CameraComponent>()) {
        out["camera"] = {{"fov", num(cam->fov)},
                         {"near", num(cam->nearClip)},
                         {"far", num(cam->farClip)},
                         {"primary", cam->primary}};
        if (is2D) out["camera"]["orthoSize"] = num(cam->orthoSize);
    }
    if (const auto* sprite = e.get<SpriteComponent>())
        out["sprite"] = {{"color", toJson(sprite->color)},
                         {"layer", sprite->layer},
                         {"texture", sprite->texturePath}};
    if (const auto* light = e.get<LightComponent>())
        out["light"] = {{"type", lightTypes[static_cast<int>(light->type)]},
                        {"color", toJson(light->color)},
                        {"intensity", num(light->intensity)},
                        {"range", num(light->range)},
                        {"innerAngle", num(light->innerAngle)},
                        {"outerAngle", num(light->outerAngle)}};
    if (const auto* mr = e.get<MeshRendererComponent>())
        out["meshRenderer"] = {{"mesh", mr->mesh ? mr->mesh->source : mr->meshSource},
                               {"material", toJson(mr->material)}};
    if (const auto* mr = e.get<MeshRendererComponent>(); mr && mr->visibility != Visibility::Everywhere)
        out["meshRenderer"]["visibility"] = visibilities[static_cast<int>(mr->visibility)];
    if (const auto* p = e.get<PortalComponent>())
        out["portal"] = {{"target", {{"entity", idText(p->target)}}},
                         {"size", toJson(p->size)},
                         {"color", toJson(p->color)},
                         {"open", num(p->open)}};
    if (const auto* smr = e.get<SkinnedMeshRendererComponent>()) {
        // Clips are stored by name: their order changes when a model is re-exported.
        std::string clip = smr->clipName;
        if (smr->model) {
            const auto& clips = smr->model->clips();
            clip = smr->clip >= 0 && smr->clip < static_cast<int>(clips.size()) ? clips[smr->clip].name : "";
        }
        out["skinnedMesh"] = {{"model", smr->modelPath},   {"clip", clip},
                              {"speed", num(smr->speed)},  {"loop", smr->loop},
                              {"playing", smr->playing},   {"material", toJson(smr->material)}};
    }
    if (const auto* c = e.get<ColliderComponent>())
        out["collider"] = {{"shape", colliderShapes[static_cast<int>(c->shape)]},
                           {"size", toJson(c->size)},
                           {"radius", num(c->radius)},
                           {"offset", toJson(c->offset)},
                           {"trigger", c->trigger},
                           {"friction", num(c->friction)},
                           {"bounciness", num(c->bounciness)}};
    if (const auto* b = e.get<RigidBodyComponent>())
        out["rigidBody"] = {{"velocity", toJson(b->velocity)},
                            {"mass", num(b->mass)},
                            {"gravityScale", num(b->gravityScale)},
                            {"damping", num(b->damping)},
                            {"kinematic", b->kinematic}};
    if (const auto* b = e.get<RigidBodyComponent>(); b && b->keepUpright) out["rigidBody"]["keepUpright"] = true;
    if (const auto* a = e.get<AudioSourceComponent>())
        out["audio"] = {{"clip", a->clip},
                        {"volume", num(a->volume)},
                        {"pitch", num(a->pitch)},
                        {"range", num(a->range)},
                        {"loop", a->loop},
                        {"playOnStart", a->playOnStart},
                        {"spatial", a->spatial}};
    if (const auto* sc = e.get<ScriptComponent>(); sc && !sc->slots.empty()) {
        json& scripts = out["scripts"] = json::array();
        for (const auto& slot : sc->slots) {
            json props = json::object();
            for (const auto& [name, value] : slot.props) props[name] = propToJson(value);
            scripts.push_back({{"type", slot.type}, {"props", std::move(props)}});
        }
    }
    return out;
}

void read(const json& j, Entity& e) {
    auto component = [&](const char* key, auto&& fill) {
        if (auto it = j.find(key); it != j.end() && it->is_object()) fill(*it);
    };
    component("transform", [&](const json& c) {
        Transform& t = e.transform();
        read(c, "position", t.position);
        read(c, "rotation", t.rotation);
        read(c, "scale", t.scale);
    });
    component("camera", [&](const json& c) {
        auto& cam = e.add<CameraComponent>();
        read(c, "fov", cam.fov);
        read(c, "near", cam.nearClip);
        read(c, "far", cam.farClip);
        read(c, "primary", cam.primary);
        read(c, "orthoSize", cam.orthoSize);
    });
    component("sprite", [&](const json& c) {
        auto& sprite = e.add<SpriteComponent>();
        read(c, "color", sprite.color);
        read(c, "layer", sprite.layer);
        read(c, "texture", sprite.texturePath);
    });
    component("light", [&](const json& c) {
        auto& light = e.add<LightComponent>();
        readEnum(c, "type", lightTypes, light.type);
        read(c, "color", light.color);
        read(c, "intensity", light.intensity);
        read(c, "range", light.range);
        read(c, "innerAngle", light.innerAngle);
        read(c, "outerAngle", light.outerAngle);
    });
    component("meshRenderer", [&](const json& c) {
        auto& mr = e.add<MeshRendererComponent>();
        read(c, "mesh", mr.meshSource);
        read(c.value("material", json::object()), mr.material);
        readEnum(c, "visibility", visibilities, mr.visibility);
    });
    component("portal", [&](const json& c) {
        auto& portal = e.add<PortalComponent>();
        if (auto it = c.find("target"); it != c.end() && it->is_object()) portal.target = idFrom(it->value("entity", json()));
        read(c, "size", portal.size);
        read(c, "color", portal.color);
        read(c, "open", portal.open);
    });
    component("skinnedMesh", [&](const json& c) {
        auto& smr = e.add<SkinnedMeshRendererComponent>();
        smr.material.shader = "skinned";
        read(c, "model", smr.modelPath);
        read(c, "clip", smr.clipName);
        read(c, "speed", smr.speed);
        read(c, "loop", smr.loop);
        read(c, "playing", smr.playing);
        read(c.value("material", json::object()), smr.material);
    });
    component("collider", [&](const json& c) {
        auto& collider = e.add<ColliderComponent>();
        readEnum(c, "shape", colliderShapes, collider.shape);
        read(c, "size", collider.size);
        read(c, "radius", collider.radius);
        read(c, "offset", collider.offset);
        read(c, "trigger", collider.trigger);
        read(c, "friction", collider.friction);
        read(c, "bounciness", collider.bounciness);
    });
    component("rigidBody", [&](const json& c) {
        auto& body = e.add<RigidBodyComponent>();
        read(c, "velocity", body.velocity);
        read(c, "mass", body.mass);
        read(c, "gravityScale", body.gravityScale);
        read(c, "damping", body.damping);
        read(c, "kinematic", body.kinematic);
        read(c, "keepUpright", body.keepUpright);
    });
    component("audio", [&](const json& c) {
        auto& source = e.add<AudioSourceComponent>();
        read(c, "clip", source.clip);
        read(c, "volume", source.volume);
        read(c, "pitch", source.pitch);
        read(c, "range", source.range);
        read(c, "loop", source.loop);
        read(c, "playOnStart", source.playOnStart);
        read(c, "spatial", source.spatial);
    });
    if (auto it = j.find("scripts"); it != j.end() && it->is_array() && !it->empty()) {
        auto& sc = e.add<ScriptComponent>();
        for (const json& js : *it) {
            if (!js.is_object()) continue;
            ScriptSlot slot;
            read(js, "type", slot.type);
            if (auto props = js.find("props"); props != js.end() && props->is_object())
                for (const auto& [name, value] : props->items())
                    slot.props.emplace_back(name, propFromJson(value));
            sc.slots.push_back(std::move(slot));
        }
    }
}

// Prefab entity ids -> uuids inside one instance. The root keeps the uuid the
// scene gave it, so references to the instance do not depend on the file.
IdMap memberIds(const PrefabSource& base, uint64_t instance) {
    IdMap ids;
    for (const json& e : base.entities) {
        const uint64_t source = idFrom(e["id"]);
        ids[source] = source == base.root ? instance : memberId(instance, source);
    }
    return ids;
}

using Members = std::unordered_map<uint64_t, const Entity*>; // by source id

Members membersOf(const std::vector<const Entity*>& entities, uint64_t instance) {
    Members members;
    for (const Entity* e : entities)
        if (const auto* link = e->get<PrefabLink>(); link && link->instance == instance)
            members[link->source] = e;
    return members;
}

json instanceJson(const Entity& root, const Members& members, bool is2D) {
    const PrefabLink& link = *root.get<PrefabLink>();
    json out = {{"id", idText(root.uuid())}, {"prefab", link.path}};
    if (root.parent()) out["parent"] = idText(root.parent()->uuid());

    json base = link.base->entities, patches = json::object(), removed = json::array();
    remapIds(base, memberIds(*link.base, link.instance));
    for (size_t i = 0; i < base.size(); ++i) {
        const json& source = link.base->entities[i]["id"];
        const auto it = members.find(idFrom(source));
        if (it == members.end())
            removed.push_back(source);
        else if (json patch = diffEntity(base[i], toJson(*it->second, is2D)); !patch.empty())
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

// --------------------------------------------------------------------- write

std::filesystem::path SceneSerializer::resolve(const std::string& path) const {
    if (renderer_) return renderer_->resolvePath(path);
    return root_ / path;
}

// New files go into the project. resolve() would fall back to the engine's own
// assets for a file that does not exist yet.
std::filesystem::path SceneSerializer::destination(const std::string& path) const {
    return (renderer_ ? std::filesystem::path(renderer_->assetRoot()) : root_) / path;
}

std::string SceneSerializer::write(const std::vector<const Entity*>& entities) const {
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
                if (root->second == e) out.push_back(instanceJson(*e, members, scene_.is2D));
                continue;
            }
        }
        out.push_back(toJson(*e, scene_.is2D));
    }
    return json{{"version", kVersion}, {"entities", std::move(out)}}.dump(2);
}

std::string SceneSerializer::serialize() const {
    std::vector<const Entity*> entities;
    for (const auto& e : scene_.entities())
        if (e->id() != skipEntity) entities.push_back(e.get());
    return write(entities);
}

bool SceneSerializer::saveToFile(const std::filesystem::path& path, std::string& error) const {
    return writeFileAtomic(path, serialize(), error);
}

// ---------------------------------------------------------------------- read

std::shared_ptr<const PrefabSource> SceneSerializer::loadPrefab(const std::string& path,
                                                                std::string& error) {
    if (auto it = prefabs_.find(path); it != prefabs_.end()) return it->second;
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
    for (const json& e : root["entities"])
        if (e.contains("prefab")) {
            error = path + " contains another prefab, which is not supported";
            return nullptr;
        }

    // Round-trip through real components to fill in defaults.
    Scene scene;
    scene.is2D = scene_.is2D;
    SceneSerializer reader(scene, root_);
    reader.build(root.dump(), scene);
    auto source = std::make_shared<PrefabSource>();
    source->entities = json::array();
    int roots = 0;
    for (const auto& e : scene.entities()) {
        if (auto* sc = e->get<ScriptComponent>(); sc && completeScript)
            for (auto& slot : sc->slots) completeScript(slot);
        source->entities.push_back(toJson(*e, scene.is2D));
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
        read(e, entity);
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
            auto& link = create(member).add<PrefabLink>();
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
    for (Entity* e : created) loadAssets(*e);
    return created;
}

void SceneSerializer::loadAssets(Entity& e) {
    if (!renderer_) return;
    auto attempt = [&](const std::string& path, auto&& load) {
        if (path.empty()) return;
        try {
            load();
        } catch (const std::exception&) {
            // Keep the path, so the Inspector can show it and saving retains it.
            warnings_.push_back("Missing asset: " + path + " (used by " + e.name + ")");
        }
    };
    auto material = [&](Material& m) {
        attempt(m.texturePath, [&] { m.texture = renderer_->loadTexture(m.texturePath); });
    };
    if (auto* sprite = e.get<SpriteComponent>())
        attempt(sprite->texturePath, [&] { sprite->texture = renderer_->loadTexture(sprite->texturePath); });
    if (auto* mr = e.get<MeshRendererComponent>()) {
        attempt(mr->meshSource, [&] { mr->mesh = renderer_->loadMesh(mr->meshSource); });
        material(mr->material);
    }
    if (auto* smr = e.get<SkinnedMeshRendererComponent>()) {
        attempt(smr->modelPath, [&] {
            smr->model = renderer_->loadSkinnedModel(smr->modelPath);
            smr->clip = smr->model->clipIndex(smr->clipName);
        });
        material(smr->material);
    }
    if (auto* source = e.get<AudioSourceComponent>())
        attempt(source->clip, [&] {
            if (!std::filesystem::exists(renderer_->resolvePath(source->clip))) throw std::runtime_error("missing");
        });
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
        build(root.dump(), next);
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
    if (renderer_) renderer_->waitIdle(); // in-flight frames may still reference scene meshes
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

std::vector<uint32_t> SceneSerializer::paste(const std::string& text, std::string& error) {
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
        const uint64_t before = idFrom(e["id"]), after = Scene::newUuid();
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
    IdMap ids;
    for (const Entity* e : inSceneOrder(scene_, set)) {
        entities.push_back(toJson(*e, scene_.is2D));
        ids[e->uuid()] = e == &root ? e->uuid() : memberId(root.uuid(), e->uuid());
        if (e != &root) continue;
        entities.back().erase("parent");
        entities.back()["transform"]["position"] = toJson(glm::vec3{0.0f});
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
                toJson(root.transform().position);
            if (root.parent()) instance["parent"] = idText(root.parent()->uuid());
            kept.push_back(std::move(instance));
        } else if (!replaced.contains(id))
            kept.push_back(std::move(e));
    }
    scene["entities"] = std::move(kept);
    remapIds(scene, ids);

    const json file = {{"version", kVersion}, {"entities", std::move(entities)}};
    if (!writeFileAtomic(destination(prefabPath), file.dump(2), error)) return {};
    return scene.dump(2);
}

std::vector<PrefabOverride> SceneSerializer::overrides(const Entity& instance) const {
    std::vector<PrefabOverride> out;
    const auto* link = instance.get<PrefabLink>();
    if (!link || !link->base) return out;
    std::unordered_set<const Entity*> set;
    withDescendants(instance, set);
    const Members members = membersOf(inSceneOrder(scene_, set), link->instance);
    if (!members.contains(link->base->root)) return out;
    const json data = instanceJson(instance, members, scene_.is2D);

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
    return scene.dump(2);
}

bool SceneSerializer::apply(const Entity& instance, std::string& error) {
    const auto* link = instance.get<PrefabLink>();
    if (!link || !link->base) {
        error = "the prefab file is missing";
        return false;
    }
    std::unordered_set<const Entity*> set;
    withDescendants(instance, set);
    const Members members = membersOf(inSceneOrder(scene_, set), link->instance);
    IdMap toSource;
    for (const auto& [source, member] : memberIds(*link->base, link->instance)) toSource[member] = source;

    json entities = json::array();
    for (const json& before : link->base->entities) {
        const uint64_t source = idFrom(before["id"]);
        const auto it = members.find(source);
        if (it == members.end()) continue;
        json e = toJson(*it->second, scene_.is2D);
        if (source == link->base->root) {
            e.erase("parent");
            for (const char* key : {"position", "rotation"})
                e["transform"][key] = before["transform"][key];
        }
        entities.push_back(std::move(e));
    }
    remapIds(entities, toSource);
    warnings_.clear();
    if (const int dropped = dropOutsideReferences(entities))
        warnings_.push_back(link->path + ": left out " + std::to_string(dropped) +
                            " reference(s) to entities outside the prefab");
    return writeFileAtomic(destination(link->path),
                           json{{"version", kVersion}, {"entities", std::move(entities)}}.dump(2), error);
}

void SceneSerializer::unpack(const Entity& instance) {
    const uint64_t id = instance.uuid();
    for (auto& e : scene_.entities())
        if (auto* link = e->get<PrefabLink>(); link && link->instance == id) e->remove<PrefabLink>();
}

} // namespace vke
