#include "vke/Scene.hpp"

#include <cmath>
#include "vke/Trace.hpp"

namespace vke {

// ---------------------------------------------------------------- transforms

glm::vec3 Transform::eulerFrom(const glm::mat3& r, const glm::vec3& near) {
    // Inverse of rotationMatrix(), which applies yaw, then pitch, then roll.
    const float sinPitch = glm::clamp(-r[2][1], -1.0f, 1.0f);
    glm::vec3 e;
    e.x = std::asin(sinPitch);
    if (std::abs(sinPitch) < 0.99999f) {
        e.y = std::atan2(r[2][0], r[2][2]);
        e.z = std::atan2(r[0][1], r[1][1]);
    } else {
        // Looking straight up or down, yaw and roll turn around the same axis.
        e.z = glm::radians(near.z);
        e.y = sinPitch > 0 ? e.z + std::atan2(r[1][0], r[0][0])
                           : std::atan2(-r[1][0], r[0][0]) - e.z;
    }
    e = glm::degrees(e);

    // The same rotation also has a flipped triple. Shift both by whole turns
    // towards `near`, so dragging past 90 or 180 degrees does not jump.
    auto closest = [&](glm::vec3 v) {
        for (int i = 0; i < 3; ++i) v[i] += 360.0f * std::round((near[i] - v[i]) / 360.0f);
        return v;
    };
    auto distance = [&](const glm::vec3& v) {
        const glm::vec3 d = glm::abs(v - near);
        return d.x + d.y + d.z;
    };
    const glm::vec3 a = closest(e);
    const glm::vec3 b = closest({180.0f - e.x, e.y + 180.0f, e.z + 180.0f});
    return distance(b) < distance(a) ? b : a;
}

Transform Transform::fromMatrix(const glm::mat4& m, const Transform& near) {
    Transform t;
    t.position = glm::vec3(m[3]);
    glm::mat3 basis(m);
    glm::vec3 sign{1.0f};
    for (int i = 0; i < 3; ++i) {
        t.scale[i] = glm::length(basis[i]);
        if (near.scale[i] < 0) sign[i] = -1.0f;
    }
    // Mirroring is only known up to an even number of flips.
    if ((glm::determinant(basis) < 0) != (sign.x * sign.y * sign.z < 0)) sign.x = -sign.x;
    t.scale *= sign;

    // Orthonormalize, tolerating the zero scale of a flattened object.
    glm::vec3 x = t.scale.x != 0 ? basis[0] / t.scale.x : glm::vec3{0.0f};
    glm::vec3 y = t.scale.y != 0 ? basis[1] / t.scale.y : glm::vec3{0.0f};
    glm::vec3 z = t.scale.z != 0 ? basis[2] / t.scale.z : glm::vec3{0.0f};
    if (x == glm::vec3{0.0f}) x = glm::cross(y, z);
    if (y == glm::vec3{0.0f}) y = glm::cross(z, x);
    if (glm::length(x) < 1e-6f || glm::length(glm::cross(x, y)) < 1e-6f) {
        t.rotation = near.rotation;
        return t;
    }
    x = glm::normalize(x);
    y = glm::normalize(y - x * glm::dot(x, y));
    t.rotation = eulerFrom(glm::mat3(x, y, glm::cross(x, y)), near.rotation);
    return t;
}

glm::mat4 Entity::worldPose() const {
    if (!parent_) return glm::translate(glm::mat4{1.0f}, transform().position) *
                         transform().rotationMatrix();
    const Transform t = Transform::fromMatrix(worldMatrix(), transform());
    return glm::translate(glm::mat4{1.0f}, t.position) * t.rotationMatrix();
}

void Entity::setWorldPosition(const glm::vec3& position) {
    const glm::mat4 toLocal = parentMatrix();
    if (glm::determinant(toLocal) == 0) return; // flattened parent: no such place
    transform().position = glm::vec3(glm::inverse(toLocal) * glm::vec4(position, 1.0f));
}

void Entity::setWorldMatrix(const glm::mat4& world, bool flat) {
    glm::mat4 local = world;
    if (parent_) {
        const glm::mat4 parent = parentMatrix(flat);
        if (glm::determinant(parent) == 0) return;
        local = glm::inverse(parent) * world;
    }
    Transform& t = transform();
    const Transform next = Transform::fromMatrix(local, flat ? t.flat() : t);
    if (flat) { // leave the components a 2D scene ignores alone
        t.position = {next.position.x, next.position.y, t.position.z};
        t.rotation.z = next.rotation.z;
        t.scale = {next.scale.x, next.scale.y, t.scale.z};
    } else {
        t.position = next.position;
        t.rotation = next.rotation;
        t.scale = next.scale;
    }
}

void Entity::setActive(bool on) {
    if (on == activeSelf_) return;
    activeSelf_ = on;
    trace("active", on ? "on" : "off", this);
    refreshActive();
}

void Entity::refreshActive() {
    const bool now = activeSelf_ && (!parent_ || parent_->active_);
    if (now == active_) return;
    active_ = now;
    for (Entity* child : children_) child->refreshActive();
}

Entity* EntityRef::get(Scene& scene) const {
    return scene.findByUuid(uuid);
}

// --------------------------------------------------------------------- scene

uint64_t Scene::newUuid() { return detail::nextUuid(); }

Scene& Scene::operator=(Scene&& other) noexcept {
    if (this == &other) return *this;
    clear();
    entities_ = std::move(other.entities_);
    serializedExtras_ = std::move(other.serializedExtras_);
    other.entities_.clear();
    is2D = other.is2D;
    assetRoot = other.assetRoot;
    // Never reuse an id that code watching the old scene may still hold.
    nextId_ = std::max(nextId_, other.nextId_);
    return *this;
}

Entity& Scene::createEntity(const std::string& name, uint64_t uuid) {
    while (!uuid || findByUuid(uuid)) uuid = newUuid();
    entities_.push_back(std::make_unique<Entity>(nextId_++, name, uuid));
    trace("spawn", {}, entities_.back().get());
    return *entities_.back();
}

void Scene::markDestroyed(Entity& entity) {
    trace("destroy", {}, &entity);
    entity.destroyed_ = true;
    for (Entity* child : entity.children_) markDestroyed(*child);
}

void Scene::destroyEntity(uint32_t id) {
    Entity* entity = find(id);
    if (!entity) return;
    if (entity->parent_) std::erase(entity->parent_->children_, entity);
    entity->parent_ = nullptr;
    markDestroyed(*entity);
    pendingDestroy_ = true;
    if (!iterating_) flushDestroyed();
}

void Scene::flushDestroyed() {
    // Callbacks may destroy more entities, so repeat until nothing is left.
    ++iterating_;
    while (pendingDestroy_) {
        pendingDestroy_ = false;
        std::vector<std::unique_ptr<Entity>> doomed;
        for (auto& e : entities_)
            if (e->destroyed_) doomed.push_back(std::move(e));
        std::erase(entities_, nullptr);
        for (auto& e : doomed)
            for (auto& [type, component] : e->components_) component->onEntityDestroyed();
    }
    --iterating_;
}

void Scene::clear() {
    serializedExtras_.clear();
    for (auto& e : entities_) e->destroyed_ = true;
    if (iterating_) { // called from inside forEach: finish the loop first
        pendingDestroy_ = true;
        return;
    }
    for (size_t i = 0; i < entities_.size(); ++i)
        for (auto& [type, component] : entities_[i]->components_) component->onEntityDestroyed();
    entities_.clear();
    pendingDestroy_ = false;
}

bool Scene::setParent(Entity& child, Entity* parent, bool keepWorldPose) {
    if (parent == child.parent_) return true;
    if (parent && (parent == &child || parent->isDescendantOf(child))) return false;
    const glm::mat4 world = child.worldMatrix(is2D);
    if (child.parent_) std::erase(child.parent_->children_, &child);
    child.parent_ = parent;
    if (parent) parent->children_.push_back(&child);
    // A bone of the old parent. One of the new parent is found before drawing.
    if (child.attachment_) child.attachment_->pose = glm::mat4{1.0f};
    if (keepWorldPose) child.setWorldMatrix(world, is2D);
    child.refreshActive();
    return true;
}

} // namespace vke
