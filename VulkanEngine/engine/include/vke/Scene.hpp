#pragma once

#include "Entity.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace vke {

// Owns the entities, in creation order. Parents are optional; destroying an
// entity destroys everything below it.
class Scene {
public:
    Scene() = default;
    ~Scene() { clear(); }
    Scene(Scene&& other) noexcept { *this = std::move(other); }
    Scene& operator=(Scene&& other) noexcept;

    // An empty scene of the same kind whose entity ids continue after this
    // one's, for building a replacement without reusing ids.
    Scene successor() const {
        Scene next;
        next.is2D = is2D;
        next.assetRoot = assetRoot;
        next.nextId_ = nextId_;
        return next;
    }

    // Set by the project, retained across scene loads and Play/Stop.
    bool is2D = false;
    // The project folder, where mesh colliders find their files. SceneSerializer sets it.
    std::filesystem::path assetRoot;

    // uuid 0 picks a fresh one. A uuid that is already taken is also replaced.
    Entity& createEntity(const std::string& name = "Entity", uint64_t uuid = 0);

    // Safe while iterating with forEach, including on the current entity: it
    // disappears from every lookup at once and is freed when the loop ends.
    void destroyEntity(uint32_t id);

    // Destroys every entity. Same contract as destroyEntity: call
    // renderer().waitIdle() first if any entity owned a mesh drawn recently.
    void clear();

    // Moves `child` below `parent` (nullptr = top level). By default its world
    // pose is kept and its local transform recomputed. Returns false and
    // changes nothing if that would put an entity below itself.
    bool setParent(Entity& child, Entity* parent, bool keepWorldPose = true);

    Entity* find(uint32_t id) {
        for (auto& e : entities_)
            if (e->id() == id && !e->destroyed_) return e.get();
        return nullptr;
    }

    Entity* findByUuid(uint64_t uuid) {
        if (!uuid) return nullptr;
        for (auto& e : entities_)
            if (e->uuid() == uuid && !e->destroyed_) return e.get();
        return nullptr;
    }

    Entity* findByName(const std::string& name) {
        for (auto& e : entities_)
            if (e->name == name && !e->destroyed_) return e.get();
        return nullptr;
    }

    // First entity that is switched on, with a CameraComponent marked primary.
    Entity* primaryCamera() {
        for (auto& e : entities_)
            if (auto* cam = e->get<CameraComponent>(); cam && cam->primary && e->active() && !e->destroyed_)
                return e.get();
        return nullptr;
    }

    // Invokes fn(Entity&, T&) for every entity that has component T and is
    // switched on. fn may create, destroy and switch entities; new ones are
    // visited too.
    template <typename T, typename F>
    void forEach(F&& fn) {
        forAll<T>([&fn](Entity& e, T& c) {
            if (e.active()) fn(e, c);
        });
    }
    // The same, with entities that are switched off. The other lookups above
    // find those as well.
    template <typename T, typename F>
    void forAll(F&& fn) {
        IterationGuard guard(*this);
        for (size_t i = 0; i < entities_.size(); ++i) {
            Entity& e = *entities_[i];
            if (e.destroyed_) continue;
            if (auto* c = e.get<T>()) fn(e, *c);
        }
    }

    // While the result exists, entities that are destroyed disappear at once
    // but stay in memory. For calling scripts, which may destroy themselves.
    [[nodiscard]] auto keepAlive() { return IterationGuard(*this); }

    std::vector<std::unique_ptr<Entity>>& entities() { return entities_; }

    static uint64_t newUuid();

private:
    friend class SceneSerializer;
    std::string serializedExtras_; // unrecognized top-level scene fields

    struct IterationGuard {
        explicit IterationGuard(Scene& s) : scene(s) { ++scene.iterating_; }
        IterationGuard(const IterationGuard&) = delete;
        ~IterationGuard() {
            if (--scene.iterating_ == 0 && scene.pendingDestroy_) scene.flushDestroyed();
        }
        Scene& scene;
    };
    void markDestroyed(Entity& entity);
    void flushDestroyed();

    std::vector<std::unique_ptr<Entity>> entities_;
    uint32_t nextId_ = 1;
    int iterating_ = 0;
    bool pendingDestroy_ = false;
};

} // namespace vke
