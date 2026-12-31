#include "vke/Components.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vke {

bool SpriteAnimationComponent::play(const std::string& name, bool restart) {
    if (!clips.contains(name)) return false;
    if (restart || name != clip) {
        clip = name;
        time = 0;
        playing = true;
    }
    return true;
}

int SpriteAnimationComponent::frame() const {
    auto it = clips.find(clip);
    if (it == clips.end() || columns <= 0 || rows <= 0) return 0;
    const auto& c = it->second;
    const int64_t total = std::min<int64_t>(int64_t(columns) * rows, std::numeric_limits<int>::max());
    const int first = std::clamp<int64_t>(c.first, 0, total - 1);
    const int count = std::clamp<int64_t>(c.count, 1, total - first);
    const double n = std::max(0., double(time) * c.fps) + 1e-5;
    if (!std::isfinite(n)) return first;
    return first + int(c.loop ? std::fmod(n, count) : std::min(n, double(count - 1)));
}

void SpriteAnimationComponent::advance(float dt) {
    auto it = clips.find(clip);
    if (!playing || it == clips.end() || dt <= 0) return;
    const auto& c = it->second;
    if (c.count <= 0 || c.fps <= 0) return;
    const float duration = c.count / c.fps;
    time += dt;
    if (time < duration) return;
    if (c.loop) time = std::fmod(time, duration);
    else {
        time = duration;
        playing = false;
    }
}

glm::vec4 SpriteAnimationComponent::uv(uint32_t textureWidth, uint32_t textureHeight) const {
    return sheetUV(columns, rows, frame(), textureWidth, textureHeight);
}

glm::vec4 sheetUV(int columns, int rows, int frame, uint32_t textureWidth, uint32_t textureHeight) {
    if (columns <= 0 || rows <= 0 || !textureWidth || !textureHeight) return {0, 0, 1, 1};
    const glm::vec2 cell = 1.f / glm::vec2(columns, rows);
    const glm::vec2 start = cell * glm::vec2(frame % columns, frame / columns);
    const glm::vec2 inset = .5f * glm::min(cell, 1.f / glm::vec2(textureWidth, textureHeight));
    return {start + inset, start + cell - inset};
}

} // namespace vke
