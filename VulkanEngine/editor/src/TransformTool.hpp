#pragma once

#include "ViewportMath.hpp"

#include <vke/Scene.hpp>

#include <algorithm>
#include <vector>

enum class Tool { Select, Move, Rotate, Scale };

// The selected entities in the order they were picked. The last one is
// active: the Inspector shows it and local axes come from it.
class Selection {
public:
    const std::vector<uint32_t>& ids() const { return ids_; }
    uint32_t active() const { return ids_.empty() ? 0 : ids_.back(); }
    bool empty() const { return ids_.empty(); }
    bool contains(uint32_t id) const { return std::find(ids_.begin(), ids_.end(), id) != ids_.end(); }
    void clear() { ids_.clear(); }
    void set(uint32_t id) { ids_.assign(id ? 1 : 0, id); }
    void add(uint32_t id) { // also makes a selected entity the active one
        std::erase(ids_, id);
        if (id) ids_.push_back(id);
    }
    void toggle(uint32_t id) {
        if (!std::erase(ids_, id)) ids_.push_back(id);
    }
    void dropMissing(vke::Scene& scene) {
        std::erase_if(ids_, [&](uint32_t id) { return !scene.find(id); });
    }

    // Leaves out entities that already follow a selected parent.
    std::vector<vke::Entity*> topLevel(vke::Scene& scene) const {
        std::vector<vke::Entity*> out;
        for (uint32_t id : ids_) {
            vke::Entity* e = scene.find(id);
            if (!e) continue;
            const vke::Entity* above = e->parent();
            while (above && !contains(above->id())) above = above->parent();
            if (!above) out.push_back(e);
        }
        return out;
    }

private:
    std::vector<uint32_t> ids_;
};

// Moves, rotates and scales a group around a shared pivot. Every result is
// computed from the pose at the start, so long drags do not collect errors.
class TransformGroup {
public:
    glm::vec3 pivot{0};
    glm::mat3 axes{1}; // handle directions in world space

    void begin(vke::Scene& scene, const Selection& selection, bool local) {
        flat_ = scene.is2D;
        items_.clear();
        const auto entities = selection.topLevel(scene);
        pivot = glm::vec3(0);
        for (vke::Entity* e : entities) {
            const glm::mat4 parent = e->parent() ? e->parent()->worldMatrix(flat_) : glm::mat4(1);
            items_.push_back({e->id(), e->transform(), parent, glm::vec3(e->worldMatrix(flat_)[3])});
            pivot += items_.back().position;
        }
        if (!items_.empty()) pivot /= float(items_.size());
        axes = glm::mat3(1);
        if (vke::Entity* e = scene.find(selection.active()); e && local)
            axes = glm::mat3(vke::Transform::fromMatrix(e->worldMatrix(flat_), {}).rotationMatrix());
    }

    bool empty() const { return items_.empty(); }
    size_t size() const { return items_.size(); }

    // Returns true if any entity changed.
    bool move(vke::Scene& scene, const glm::vec3& delta) const {
        return apply(scene, [&](const Item& item, vke::Transform& t) {
            place(item, t, item.position + delta);
        });
    }

    bool rotate(vke::Scene& scene, const glm::vec3& axis, float degrees) const {
        const glm::mat3 turn(glm::rotate(glm::mat4(1), glm::radians(degrees), axis));
        return apply(scene, [&](const Item& item, vke::Transform& t) {
            place(item, t, pivot + turn * (item.position - pivot));
            if (degrees == 0) return;
            if (flat_) { // a plain sum keeps full turns
                t.rotation.z += glm::determinant(glm::mat2(item.parent)) < 0 ? -degrees : degrees;
                return;
            }
            const auto p = vke::Transform::fromMatrix(item.parent, {});
            const glm::mat3 parent = glm::mat3(p.rotationMatrix()) *
                                     glm::mat3(glm::scale(glm::mat4(1), glm::sign(p.scale)));
            t.rotation = vke::Transform::eulerFrom(
                glm::transpose(parent) * turn * parent * glm::mat3(t.rotationMatrix()), t.rotation);
        });
    }

    // Each entity grows along its own axes, their distances along the handles.
    bool scale(vke::Scene& scene, const glm::vec3& factor) const {
        const glm::mat3 grow =
            axes * glm::mat3(glm::scale(glm::mat4(1), factor)) * glm::transpose(axes);
        return apply(scene, [&](const Item& item, vke::Transform& t) {
            place(item, t, pivot + grow * (item.position - pivot));
            t.scale *= factor;
        });
    }

    void restore(vke::Scene& scene) const {
        apply(scene, [](const Item&, vke::Transform&) {});
    }

private:
    struct Item {
        uint32_t id;
        vke::Transform start;
        glm::mat4 parent;
        glm::vec3 position;
    };

    void place(const Item& item, vke::Transform& t, const glm::vec3& world) const {
        if (world == item.position || glm::determinant(item.parent) == 0) return;
        const glm::vec3 local(glm::inverse(item.parent) * glm::vec4(world, 1));
        t.position = {local.x, local.y, flat_ ? t.position.z : local.z};
    }

    template <typename F>
    bool apply(vke::Scene& scene, F&& change) const {
        bool changed = false;
        for (const Item& item : items_) {
            vke::Entity* e = scene.find(item.id);
            if (!e) continue;
            vke::Transform next = item.start;
            change(item, next);
            vke::Transform& t = e->transform();
            changed |= t.position != next.position || t.rotation != next.rotation || t.scale != next.scale;
            t = next;
        }
        return changed;
    }

    std::vector<Item> items_;
    bool flat_ = false;
};
