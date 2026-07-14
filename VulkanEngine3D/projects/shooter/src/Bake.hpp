#pragma once

// Runtime map baking: the arena's normal and specular maps are derived from
// the diffuse photos at startup instead of shipping extra image files.
// Height = blurred luminance, normals = Sobel over it (wrap-sampled so
// tileable stays tileable), specular = contrast-stretched luminance. The
// results go up through Renderer3D::createTexture (linear, mipmapped).
// ~10 ms per 1k texture — negligible against shader compilation.

#include <vke/Core.hpp>
#include <vke/Renderer3D.hpp>

#include <stb_image.h> // implementation lives in libvke (Mesh.cpp)

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace sh {

struct BakedMaps {
    std::shared_ptr<vke::Texture> normal;   // tangent-space, linear
    std::shared_ptr<vke::Texture> specular; // r channel scales Material::specular
};

// bump:   height-to-normal slope scale (bigger = deeper relief)
// specLo/specHi: luminance window remapped to specular 0..1 (lo > hi inverts,
//                e.g. dark mortar shinier than bright brick — usually lo < hi:
//                bright wood grain = polished, dark knots = dull).
inline BakedMaps bakeMaps(vke::Renderer3D& renderer, const std::string& relPath,
                          float bump, float specLo, float specHi) {
    const std::string path = vke::assetPath(relPath);
    int w = 0, h = 0, ch = 0;
    stbi_uc* px = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!px) throw std::runtime_error("bakeMaps: cannot load " + path);

    // Luminance with a 3x3 box blur (kills JPEG noise the Sobel would amplify).
    const auto wrap = [](int v, int n) { return (v % n + n) % n; };
    std::vector<float> lum(size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const stbi_uc* p = px + (size_t(y) * w + x) * 4;
            lum[size_t(y) * w + x] =
                (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.0f;
        }
    stbi_image_free(px);

    std::vector<float> height(lum.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float s = 0.0f;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    s += lum[size_t(wrap(y + dy, h)) * w + wrap(x + dx, w)];
            height[size_t(y) * w + x] = s / 9.0f;
        }

    std::vector<unsigned char> nrm(size_t(w) * h * 4);
    std::vector<unsigned char> spc(size_t(w) * h * 4);
    const float invSpan = 1.0f / std::max(specHi - specLo, 1e-4f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto at = [&](int dx, int dy) {
                return height[size_t(wrap(y + dy, h)) * w + wrap(x + dx, w)];
            };
            // Sobel gradients, scaled into a surface slope.
            const float gx = (at(1, -1) + 2.0f * at(1, 0) + at(1, 1)) -
                             (at(-1, -1) + 2.0f * at(-1, 0) + at(-1, 1));
            const float gy = (at(-1, 1) + 2.0f * at(0, 1) + at(1, 1)) -
                             (at(-1, -1) + 2.0f * at(0, -1) + at(1, -1));
            const float nx = -gx * bump, ny = -gy * bump;
            const float inv = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);

            unsigned char* n = &nrm[(size_t(y) * w + x) * 4];
            n[0] = static_cast<unsigned char>((nx * inv * 0.5f + 0.5f) * 255.0f);
            n[1] = static_cast<unsigned char>((ny * inv * 0.5f + 0.5f) * 255.0f);
            n[2] = static_cast<unsigned char>((inv * 0.5f + 0.5f) * 255.0f);
            n[3] = 255;

            const float sv =
                std::clamp((lum[size_t(y) * w + x] - specLo) * invSpan, 0.0f, 1.0f);
            unsigned char* s = &spc[(size_t(y) * w + x) * 4];
            s[0] = s[1] = s[2] = static_cast<unsigned char>(sv * 255.0f);
            s[3] = 255;
        }

    BakedMaps maps;
    maps.normal = renderer.createTexture(nrm.data(), uint32_t(w), uint32_t(h),
                                         {.srgb = false});
    maps.specular = renderer.createTexture(spc.data(), uint32_t(w), uint32_t(h),
                                           {.srgb = false});
    return maps;
}

} // namespace sh
