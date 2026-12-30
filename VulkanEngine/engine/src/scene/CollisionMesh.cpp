#include "CollisionMesh.hpp"

#include "vke/Paths.hpp"
#include "vke/Scene.hpp"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>
#include <tiny_obj_loader.h>

#include <algorithm>
#include <map>
#include <numeric>

namespace vke {
namespace fs = std::filesystem;

BoxTree::BoxTree(const std::vector<Aabb>& boxes) : order_(boxes.size()) {
    if (boxes.empty()) return;
    std::iota(order_.begin(), order_.end(), 0);
    nodes_.reserve(boxes.size());
    nodes_.push_back({});
    split(boxes, 0, 0, int(boxes.size()));
}

void BoxTree::split(const std::vector<Aabb>& boxes, int node, int first, int count) {
    Aabb around, centers;
    for (int i = first; i < first + count; ++i) {
        around.add(boxes[order_[i]]);
        centers.add(boxes[order_[i]].center());
    }
    if (count <= 4) {
        nodes_[node] = {around, first, count};
        return;
    }
    const glm::vec3 size = centers.size();
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
    std::nth_element(order_.begin() + first, order_.begin() + first + count / 2, order_.begin() + first + count,
                     [&](int a, int b) {
                         const float x = boxes[a].center()[axis], y = boxes[b].center()[axis];
                         return x != y ? x < y : a < b;
                     });
    const int children = int(nodes_.size());
    nodes_[node] = {around, children, 0};
    nodes_.resize(nodes_.size() + 2);
    split(boxes, children, first, count / 2);
    split(boxes, children + 1, first + count / 2, count - count / 2);
}

CollisionMesh::CollisionMesh(std::vector<glm::vec3> positions, std::vector<uint32_t> triangles)
    : positions_(std::move(positions)), triangles_(std::move(triangles)) {
    std::vector<Aabb> boxes(triangles_.size() / 3);
    std::map<std::pair<uint32_t, uint32_t>, glm::vec3> open; // edges with the normal of their first triangle
    for (size_t t = 0; t < boxes.size(); ++t) {
        const uint32_t* v = &triangles_[t * 3];
        const glm::vec3 n = glm::cross(positions_[v[1]] - positions_[v[0]], positions_[v[2]] - positions_[v[0]]);
        for (int k = 0; k < 3; ++k) {
            boxes[t].add(positions_[v[k]]);
            const auto [it, fresh] = open.try_emplace(std::minmax(v[k], v[(k + 1) % 3]), n);
            if (fresh) continue;
            const float both = glm::length(n) * glm::length(it->second);
            if (glm::dot(n, it->second) < .999f * both) edges_.push_back(it->first);
            open.erase(it);
        }
    }
    for (const auto& [edge, n] : open) edges_.push_back(edge);
    tree_ = BoxTree(boxes);
}

namespace {

void readObj(const std::string& file, std::vector<glm::vec3>& positions, std::vector<uint32_t>& triangles) {
    tinyobj::ObjReaderConfig config;
    config.triangulate = true;
    tinyobj::ObjReader reader;
    if (!reader.ParseFromFile(file, config)) throw std::runtime_error(reader.Error());
    const auto& v = reader.GetAttrib().vertices;
    for (size_t i = 0; i + 2 < v.size(); i += 3) positions.emplace_back(v[i], v[i + 1], v[i + 2]);
    for (const auto& shape : reader.GetShapes())
        for (const auto& index : shape.mesh.indices) triangles.push_back(uint32_t(index.vertex_index));
}

// The nodes Mesh::loadGLB draws, at the same place.
void readGlb(const std::string& file, std::vector<glm::vec3>& positions, std::vector<uint32_t>& triangles) {
    cgltf_options options{};
    cgltf_data* parsed = nullptr;
    const bool ok = cgltf_parse_file(&options, file.c_str(), &parsed) == cgltf_result_success &&
                    cgltf_load_buffers(&options, parsed, file.c_str()) == cgltf_result_success;
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(parsed, cgltf_free);
    if (!ok) throw std::runtime_error("not a readable .glb file");
    for (cgltf_size n = 0; n < data->nodes_count; ++n) {
        const cgltf_node& node = data->nodes[n];
        if (!node.mesh) continue;
        glm::mat4 world{1};
        if (!node.skin) {
            float m[16];
            cgltf_node_transform_world(&node, m);
            world = glm::make_mat4(m);
        }
        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
            const cgltf_primitive& part = node.mesh->primitives[p];
            const cgltf_accessor* source = nullptr;
            for (cgltf_size a = 0; a < part.attributes_count; ++a)
                if (part.attributes[a].type == cgltf_attribute_type_position) source = part.attributes[a].data;
            if (!source || part.type != cgltf_primitive_type_triangles) continue;
            const auto base = uint32_t(positions.size());
            for (cgltf_size i = 0; i < source->count; ++i) {
                float at[3]{};
                cgltf_accessor_read_float(source, i, at, 3);
                positions.push_back(world * glm::vec4(at[0], at[1], at[2], 1));
            }
            const cgltf_size count = part.indices ? part.indices->count : source->count;
            for (cgltf_size i = 0; i < count; ++i)
                triangles.push_back(base + uint32_t(part.indices ? cgltf_accessor_read_index(part.indices, i) : i));
        }
    }
}

} // namespace

std::shared_ptr<const CollisionMesh> loadCollisionMesh(const fs::path& file, std::string& error) {
    struct Entry {
        std::weak_ptr<const CollisionMesh> mesh;
        fs::file_time_type changed;
    };
    static std::map<std::string, Entry> cache;
    std::error_code ec;
    const auto changed = fs::last_write_time(file, ec);
    Entry& entry = cache[file.lexically_normal().string()];
    if (auto mesh = entry.mesh.lock(); mesh && !ec && entry.changed == changed) return mesh;
    try {
        if (ec) throw std::runtime_error("no such file");
        std::vector<glm::vec3> positions;
        std::vector<uint32_t> triangles;
        const auto kind = file.extension();
        if (kind == ".obj") readObj(file.string(), positions, triangles);
        else if (kind == ".glb") readGlb(file.string(), positions, triangles);
        else throw std::runtime_error("neither .obj nor .glb");
        triangles.resize(triangles.size() / 3 * 3);
        for (uint32_t i : triangles)
            if (i >= positions.size()) throw std::runtime_error("broken triangle list");
        if (triangles.empty()) throw std::runtime_error("no triangles");
        auto mesh = std::make_shared<const CollisionMesh>(std::move(positions), std::move(triangles));
        entry = {mesh, changed};
        return mesh;
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

std::shared_ptr<const CollisionMesh> loadCollisionMesh(const Scene& scene, const std::string& source, std::string& error) {
    if (!source.starts_with("model:")) {
        error = "needs a model, as in model:assets/level.glb";
        return nullptr;
    }
    const std::string path = source.substr(6);
    std::error_code ec;
    const fs::path inProject = scene.assetRoot / path;
    return loadCollisionMesh(fs::exists(inProject, ec) ? inProject : fs::path(assetPath(path)), error);
}

} // namespace vke
