#pragma once

#include "Components.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <typeindex>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vke {

class Scene;

// A named object in the scene holding an arbitrary set of components.
// Every entity is created with a Transform.
class Entity {
public:
    Entity(uint32_t id, std::string name, uint64_t uuid = 0)
        : name(std::move(name)), id_(id), uuid_(uuid) {
        add<Transform>();
    }

    Entity(const Entity&) = delete;
    Entity& operator=(const Entity&) = delete;

    template <typename T, typename... Args>
    T& add(Args&&... args) {
        auto component = std::make_unique<T>(std::forward<Args>(args)...);
        T& ref = *component;
        components_[std::type_index(typeid(T))] = std::move(component);
        if constexpr (std::is_same_v<T, BoneAttachmentComponent>) attachment_ = &ref;
        return ref;
    }

    template <typename T>
    T* get() const {
        auto it = components_.find(std::type_index(typeid(T)));
        return it == components_.end() ? nullptr : static_cast<T*>(it->second.get());
    }

    // First live script of this class, or null. Defined in Script.hpp.
    template <typename T>
    T* script();

    template <typename T>
    bool has() const {
        return components_.contains(std::type_index(typeid(T)));
    }

    template <typename T>
    void remove() {
        static_assert(!std::is_same_v<T, Transform>, "Transform cannot be removed");
        components_.erase(std::type_index(typeid(T)));
        if constexpr (std::is_same_v<T, BoneAttachmentComponent>) attachment_ = nullptr;
    }

    // Relative to the parent, or to one of its bones with a
    // BoneAttachmentComponent. See worldMatrix() for the final placement.
    Transform& transform() const { return *get<Transform>(); }

    // Switched off, an entity and everything below it stays in the scene but
    // is not drawn, lit, heard, touched or updated. Entities below keep their
    // own setting. onStart waits until its entity is on for the first time.
    void setActive(bool on);
    bool active() const { return active_; }         // itself and everything above it
    bool activeSelf() const { return activeSelf_; } // its own setting, as in files

    // Valid until the scene is reloaded. uuid() is the one stored in files.
    uint32_t id() const { return id_; }
    uint64_t uuid() const { return uuid_; }

    // ---- hierarchy: change it with Scene::setParent ---------------------------
    Entity* parent() const { return parent_; }
    const std::vector<Entity*>& children() const { return children_; }
    bool isDescendantOf(const Entity& other) const {
        for (const Entity* e = parent_; e; e = e->parent_)
            if (e == &other) return true;
        return false;
    }

    // `flat` combines only what a 2D scene uses, see Transform::flat().
    glm::mat4 worldMatrix(bool flat = false) const {
        const glm::mat4 local = flat ? transform().flat().matrix() : transform().matrix();
        return parent_ ? parentMatrix(flat) * local : local;
    }
    // What transform() is relative to, in the world.
    glm::mat4 parentMatrix(bool flat = false) const {
        if (!parent_) return glm::mat4{1.0f};
        const glm::mat4 above = parent_->worldMatrix(flat);
        return attachment_ ? above * attachment_->pose : above;
    }
    // World matrix without scale, for cameras, lights and listeners.
    glm::mat4 worldPose() const;
    glm::vec3 worldPosition() const { return glm::vec3(worldMatrix()[3]); }
    void setWorldPosition(const glm::vec3& position);
    void setWorldMatrix(const glm::mat4& world, bool flat = false);

    std::string name;

private:
    friend class Scene;
    void refreshActive();

    uint32_t id_;
    uint64_t uuid_;
    bool destroyed_ = false; // removal is pending until Scene::forEach returns
    bool activeSelf_ = true, active_ = true;
    BoneAttachmentComponent* attachment_ = nullptr; // one of components_
    Entity* parent_ = nullptr;
    std::vector<Entity*> children_;
    std::unordered_map<std::type_index, std::unique_ptr<Component>> components_;
};

// A reference to another entity that survives saving, duplicating and
// prefabs. Usable as a script property.
struct EntityRef {
    uint64_t uuid = 0;

    EntityRef() = default;
    explicit EntityRef(uint64_t uuid) : uuid(uuid) {}
    EntityRef(const Entity& entity) : uuid(entity.uuid()) {}

    Entity* get(Scene& scene) const; // nullptr when empty or destroyed
    explicit operator bool() const { return uuid != 0; }
    bool operator==(const EntityRef&) const = default;
};

} // namespace vke
