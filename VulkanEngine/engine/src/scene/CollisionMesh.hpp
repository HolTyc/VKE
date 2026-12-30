#pragma once

// The triangles of a model file, with a tree to find them quickly. Read
// without a graphics driver.

#include <glm/glm.hpp>

#include <algorithm>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace vke {

class Scene;

struct Aabb {
    glm::vec3 lo{std::numeric_limits<float>::infinity()}, hi{-std::numeric_limits<float>::infinity()};

    bool empty() const { return lo.x > hi.x; }
    glm::vec3 center() const { return (lo + hi) * .5f; }
    glm::vec3 size() const { return hi - lo; }
    void add(const glm::vec3& p) { lo = glm::min(lo, p), hi = glm::max(hi, p); }
    void add(const Aabb& b) { lo = glm::min(lo, b.lo), hi = glm::max(hi, b.hi); }
    bool overlaps(const Aabb& b) const {
        return lo.x <= b.hi.x && b.lo.x <= hi.x && lo.y <= b.hi.y && b.lo.y <= hi.y && lo.z <= b.hi.z && b.lo.z <= hi.z;
    }
    Aabb transformed(const glm::mat4& m) const {
        const glm::vec3 c = m * glm::vec4(center(), 1), half = size() * .5f;
        glm::vec3 reach(0);
        for (int i = 0; i < 3; ++i) reach += glm::abs(glm::vec3(m[i])) * half[i];
        return {c - reach, c + reach};
    }
    // Where a line enters, or infinity.
    float entry(const glm::vec3& origin, const glm::vec3& inverseDirection) const {
        const glm::vec3 a = (lo - origin) * inverseDirection, b = (hi - origin) * inverseDirection;
        const glm::vec3 near = glm::min(a, b), far = glm::max(a, b);
        const float enter = std::max({near.x, near.y, near.z, 0.f}), leave = std::min({far.x, far.y, far.z});
        return enter <= leave ? enter : std::numeric_limits<float>::infinity();
    }
};

// Finds boxes by place. The same boxes always give the same order of visits.
class BoxTree {
public:
    BoxTree() = default;
    explicit BoxTree(const std::vector<Aabb>& boxes);

    template <class Visit>
    void overlapping(const Aabb& box, Visit&& visit, int node = 0) const {
        if (nodes_.empty() || !nodes_[node].box.overlaps(box)) return;
        const Node& n = nodes_[node];
        for (int i = 0; i < n.count; ++i) visit(order_[n.first + i]);
        if (n.count) return;
        overlapping(box, visit, n.first);
        overlapping(box, visit, n.first + 1);
    }
    // Boxes on a line, the nearer half first. visit may shorten `distance`.
    template <class Visit>
    void along(const glm::vec3& origin, const glm::vec3& direction, float& distance, Visit&& visit, int node = 0) const {
        glm::vec3 inverse;
        for (int i = 0; i < 3; ++i) inverse[i] = 1 / (direction[i] == 0 ? 1e-20f : direction[i]);
        if (nodes_.empty() || nodes_[node].box.entry(origin, inverse) > distance) return;
        const Node& n = nodes_[node];
        for (int i = 0; i < n.count; ++i) visit(order_[n.first + i]);
        if (n.count) return;
        const bool swap = nodes_[n.first + 1].box.entry(origin, inverse) < nodes_[n.first].box.entry(origin, inverse);
        along(origin, direction, distance, visit, n.first + swap);
        along(origin, direction, distance, visit, n.first + !swap);
    }
    Aabb bounds() const { return nodes_.empty() ? Aabb{} : nodes_[0].box; }

private:
    struct Node {
        Aabb box;
        int first, count; // boxes of a leaf, or with count 0 the first of two children
    };
    void split(const std::vector<Aabb>& boxes, int node, int first, int count);
    std::vector<Node> nodes_;
    std::vector<int> order_;
};

class CollisionMesh {
public:
    CollisionMesh(std::vector<glm::vec3> positions, std::vector<uint32_t> triangles);

    int triangles() const { return int(triangles_.size() / 3); }
    const glm::vec3& corner(int triangle, int k) const { return positions_[triangles_[triangle * 3 + k]]; }
    const BoxTree& tree() const { return tree_; }
    const std::vector<std::pair<uint32_t, uint32_t>>& edges() const { return edges_; } // for drawing, without those inside flat faces
    const std::vector<glm::vec3>& positions() const { return positions_; }

private:
    std::vector<glm::vec3> positions_;
    std::vector<uint32_t> triangles_;
    std::vector<std::pair<uint32_t, uint32_t>> edges_;
    BoxTree tree_;
};

// Reads a .obj or .glb file with the same geometry the renderer draws. Files
// that are in use are shared until they change on disk.
std::shared_ptr<const CollisionMesh> loadCollisionMesh(const std::filesystem::path& file, std::string& error);
// "model:<path>" as in MeshRendererComponent, relative to the scene's project.
std::shared_ptr<const CollisionMesh> loadCollisionMesh(const Scene& scene, const std::string& source, std::string& error);

} // namespace vke
