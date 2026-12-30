#pragma once

// What the static (Mesh.cpp) and skinned (SkinnedModel.cpp) glTF loaders have
// in common: reading triangles, materials and images. Exactly one TU (Mesh.cpp)
// defines CGLTF_IMPLEMENTATION / STB_IMAGE_IMPLEMENTATION before including
// this header; everyone else gets declarations only.

#include "vke/Mesh.hpp"

#include <cgltf.h>
#include <stb_image.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <climits>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace vke {

struct GltfFile {
    cgltf_data* data = nullptr;
    explicit GltfFile(const std::string& path) {
        cgltf_options options{};
        if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success ||
            cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success) {
            cgltf_free(data);
            throw std::runtime_error("Failed to load GLB '" + path + "'");
        }
    }
    ~GltfFile() { cgltf_free(data); }
    GltfFile(const GltfFile&) = delete;
    GltfFile& operator=(const GltfFile&) = delete;
    const cgltf_data* operator->() const { return data; }
};

inline const cgltf_accessor* find(const cgltf_primitive& prim, cgltf_attribute_type type, int set) {
    for (cgltf_size i = 0; i < prim.attributes_count; ++i)
        if (prim.attributes[i].type == type && prim.attributes[i].index == set) return prim.attributes[i].data;
    return nullptr;
}

// Collects the triangles of a file, grouped by material.
class GltfGeometry {
public:
    GltfGeometry(const std::string& path, const TextureFactory& textures)
        : folder_(std::filesystem::path(path).parent_path()), textures_(textures) {}

    std::vector<Vertex> vertices;
    // Vertex colors with the texture's color at that point, for shaders that
    // do not read textures.
    std::vector<glm::vec3> flatColors;
    bool textured() const { return std::any_of(parts_.begin(), parts_.end(), [](const Part& p) { return p.image; }); }

    // Appends the primitive's vertices, moved by `world`. Returns how many
    // there were, 0 for anything that is not made of triangles.
    size_t add(const cgltf_primitive& prim, const glm::mat4& world) {
        const cgltf_accessor* pos = find(prim, cgltf_attribute_type_position, 0);
        if (prim.type != cgltf_primitive_type_triangles || !pos) return 0;
        Part& part = parts_[partOf(prim.material)];
        const auto& view = prim.material ? prim.material->pbr_metallic_roughness.base_color_texture : cgltf_texture_view{};
        const int uvSet = view.has_transform && view.transform.has_texcoord ? view.transform.texcoord : view.texcoord;
        const cgltf_accessor* nrm = find(prim, cgltf_attribute_type_normal, 0);
        const cgltf_accessor* uv = find(prim, cgltf_attribute_type_texcoord, uvSet);
        const cgltf_accessor* col = find(prim, cgltf_attribute_type_color, 0);

        const glm::mat3 normals = glm::mat3(glm::transpose(glm::inverse(world)));
        const auto base = static_cast<uint32_t>(vertices.size());
        for (cgltf_size i = 0; i < pos->count; ++i) {
            Vertex v{};
            float f[4] = {0, 0, 0, 1};
            cgltf_accessor_read_float(pos, i, f, 3);
            v.position = glm::vec3(world * glm::vec4(f[0], f[1], f[2], 1.0f));
            if (nrm) {
                cgltf_accessor_read_float(nrm, i, f, 3);
                v.normal = glm::normalize(normals * glm::vec3(f[0], f[1], f[2]));
            }
            if (uv) {
                cgltf_accessor_read_float(uv, i, f, 2);
                v.uv = moved({f[0], f[1]}, view);
            }
            if (col) {
                cgltf_accessor_read_float(col, i, f, 4);
                v.color = {f[0], f[1], f[2]};
            }
            v.color *= part.color;
            vertices.push_back(v);
            flatColors.push_back(part.image ? v.color * part.image->at(v.uv) : v.color);
        }
        for (cgltf_size i = 0, n = prim.indices ? prim.indices->count : pos->count; i < n; ++i)
            part.indices.push_back(base + static_cast<uint32_t>(prim.indices ? cgltf_accessor_read_index(prim.indices, i) : i));
        return pos->count;
    }

    // The index buffer and the ranges in it, once everything is added.
    std::vector<uint32_t> indices(std::vector<Submesh>& submeshes) const {
        std::vector<uint32_t> out;
        for (const Part& part : parts_) {
            submeshes.push_back(part.submesh);
            submeshes.back().first = static_cast<uint32_t>(out.size());
            submeshes.back().count = static_cast<uint32_t>(part.indices.size());
            out.insert(out.end(), part.indices.begin(), part.indices.end());
        }
        return out;
    }

private:
    struct Pixels {
        int width = 0, height = 0;
        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> rgba{nullptr, stbi_image_free};

        // The nearest texel, as linear color.
        glm::vec3 at(glm::vec2 uv) const {
            uv -= glm::floor(uv);
            const int x = std::min(int(uv.x * float(width)), width - 1), y = std::min(int(uv.y * float(height)), height - 1);
            const stbi_uc* p = rgba.get() + (size_t(y) * width + x) * 4;
            auto linear = [](stbi_uc byte) {
                const float c = byte / 255.f;
                return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
            };
            return {linear(p[0]), linear(p[1]), linear(p[2])};
        }
        bool translucent() const {
            for (size_t i = 0, n = size_t(width) * height; i < n; ++i)
                if (rgba.get()[i * 4 + 3] < 250) return true;
            return false;
        }
    };
    struct Part {
        Submesh submesh;
        glm::vec3 color{1};
        const Pixels* image = nullptr;
        std::vector<uint32_t> indices;
    };

    static glm::vec2 moved(glm::vec2 uv, const cgltf_texture_view& view) { // KHR_texture_transform
        if (!view.has_transform) return uv;
        const auto& t = view.transform;
        uv *= glm::vec2(t.scale[0], t.scale[1]);
        const float c = std::cos(t.rotation), s = std::sin(t.rotation);
        return glm::vec2(c * uv.x + s * uv.y, c * uv.y - s * uv.x) + glm::vec2(t.offset[0], t.offset[1]);
    }

    // Null when the image is missing or in a format we cannot read.
    const Pixels* pixels(const cgltf_texture_view& view) {
        const cgltf_image* image = view.texture ? view.texture->image : nullptr;
        if (!image) return nullptr;
        auto [it, fresh] = images_.try_emplace(image);
        Pixels& out = it->second;
        if (fresh) {
            int channels = 0;
            if (image->buffer_view) {
                const uint8_t* bytes = cgltf_buffer_view_data(image->buffer_view);
                if (bytes && image->buffer_view->size <= INT_MAX)
                    out.rgba.reset(stbi_load_from_memory(bytes, int(image->buffer_view->size), &out.width, &out.height, &channels, 4));
            } else if (image->uri) {
                out.rgba.reset(stbi_load((folder_ / image->uri).string().c_str(), &out.width, &out.height, &channels, 4));
            }
        }
        return out.rgba ? &out : nullptr;
    }

    std::shared_ptr<Texture> texture(const cgltf_texture_view& view, bool srgb) {
        const Pixels* image = pixels(view);
        if (!image || !textures_) return nullptr;
        auto& texture = uploaded_[{image, srgb}];
        if (!texture) texture = textures_(image->rgba.get(), uint32_t(image->width), uint32_t(image->height), srgb);
        return texture;
    }

    size_t partOf(const cgltf_material* material) {
        const auto [it, fresh] = partOf_.try_emplace(material, parts_.size());
        if (!fresh) return it->second;
        Part& part = parts_.emplace_back();
        if (!material) return it->second;
        const auto& pbr = material->pbr_metallic_roughness;
        const float* c = pbr.base_color_factor;
        part.color = {c[0], c[1], c[2]};
        part.image = pixels(pbr.base_color_texture);
        Submesh& out = part.submesh;
        if (material->name) out.material = material->name;
        out.texture = texture(pbr.base_color_texture, true);
        out.normalTexture = texture(material->normal_texture, false);
        if (material->alpha_mode == cgltf_alpha_mode_mask) out.cutoff = material->alpha_cutoff;
        // Exporters often mark solid materials as blended.
        if (material->alpha_mode == cgltf_alpha_mode_blend) {
            out.alpha = c[3];
            out.transparent = c[3] < 1 || (part.image && part.image->translucent());
        }
        return it->second;
    }

    std::filesystem::path folder_;
    const TextureFactory& textures_;
    std::vector<Part> parts_;
    std::unordered_map<const cgltf_material*, size_t> partOf_;
    std::unordered_map<const cgltf_image*, Pixels> images_;
    std::map<std::pair<const Pixels*, bool>, std::shared_ptr<Texture>> uploaded_;
};

} // namespace vke
