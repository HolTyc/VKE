#include "SpriteShadows.hpp"

#include "Shapes.hpp"

#include <array>

namespace vke {
namespace {

using glm::vec2, glm::vec3;

// Is the side from a to b, of something with its middle at `inside`, turned
// away from the light?
bool atTheBack(const vec2& from, const vec2& a, const vec2& b, const vec2& inside) {
    vec2 out(a.y - b.y, b.x - a.x);
    if (glm::dot(out, inside - a) > 0) out = -out;
    return glm::dot(out, a - from) > 0;
}

void darken(std::vector<vec3>& out, const vec2& from, const vec2& a, const vec2& b) {
    const vec3 nearA(a, 1), nearB(b, 1), farA(a - from, 0), farB(b - from, 0);
    out.insert(out.end(), {nearA, nearB, farB, nearA, farB, farA});
}

void behindTiles(const Entity& e, const TilemapComponent& map, const vec2& from, float range, std::vector<vec3>& out) {
    std::array<bool, 256> blocks{};
    bool any = false;
    for (const auto& [symbol, tile] : map.legend)
        if (symbol.size() == 1) any |= blocks[static_cast<unsigned char>(symbol[0])] = tile.solid && tile.castShadows;
    const glm::mat4 pose = e.worldMatrix(true);
    if (!any || !(map.tileSize > 0) || glm::determinant(glm::mat2(pose)) == 0) return;

    // In tiles, with rows downwards: corner 0, 0 is the top left of the map.
    const glm::mat4 toMap = glm::inverse(pose);
    const vec2 local = vec2(toMap * glm::vec4(from, 0, 1)) / map.tileSize;
    const vec2 light(local.x + .5f, .5f - local.y);
    const float reach = range / map.tileSize * std::hypot(glm::length(vec2(toMap[0])), glm::length(vec2(toMap[1])));
    if (!std::isfinite(reach + light.x + light.y)) return;
    const auto cell = [](float v) { return int(std::floor(std::clamp(v, -1e6f, 1e6f))); };
    const int own[] = {cell(light.x), cell(light.y)};
    const auto solid = [&](int x, int y) {
        return y >= 0 && y < int(map.rows.size()) && x >= 0 && x < int(map.rows[y].size()) && !(x == own[0] && y == own[1]) &&
               blocks[static_cast<unsigned char>(map.rows[y][x])];
    };
    const auto corner = [&](float x, float y) {
        return vec2(pose * glm::vec4((x - .5f) * map.tileSize, (.5f - y) * map.tileSize, 0, 1));
    };
    for (int y = std::max(cell(light.y - reach), 0); y <= std::min(cell(light.y + reach), int(map.rows.size()) - 1); ++y)
        for (int x = std::max(cell(light.x - reach), 0); x <= std::min(cell(light.x + reach), int(map.rows[y].size()) - 1); ++x) {
            if (!solid(x, y)) continue;
            // Only the outline of touching tiles matters.
            constexpr int sides[4][6] = {{0, -1, 0, 0, 1, 0}, {1, 0, 1, 0, 1, 1}, {0, 1, 1, 1, 0, 1}, {-1, 0, 0, 1, 0, 0}};
            for (const auto& [dx, dy, ax, ay, bx, by] : sides) {
                if (solid(x + dx, y + dy)) continue;
                const vec2 a = corner(float(x + ax), float(y + ay)), b = corner(float(x + bx), float(y + by));
                if (atTheBack(from, a, b, corner(x + .5f, y + .5f))) darken(out, from, a, b);
            }
        }
}

// What a sprite blocks light with: its collider, or its own rectangle.
std::vector<vec2> outline(Scene& scene, Entity& e) {
    std::vector<vec2> points;
    auto* collider = e.get<ColliderComponent>();
    if (!collider || collider->trigger || collider->shape == ColliderComponent::Shape::Mesh) {
        const glm::mat4 pose = e.worldMatrix(true);
        for (const vec2& p : {vec2(-.5f, -.5f), vec2(.5f, -.5f), vec2(.5f, .5f), vec2(-.5f, .5f)})
            points.push_back(pose * glm::vec4(p, 0, 1));
        return points;
    }
    const shapes::Shape s = shapes::place(scene, e, *collider).shape;
    if (s.kind == shapes::Shape::Kind::Box) {
        for (const vec2& p : {vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, 1)})
            points.push_back(vec2(s.center + s.axes * (s.half * vec3(p, 0))));
        return points;
    }
    constexpr int parts = 32;
    for (int i = 0; i < parts; ++i) {
        const float angle = 6.2831853f * (i + .5f) / parts;
        const vec3 way(std::cos(angle), std::sin(angle), 0);
        points.push_back(vec2(s.center + way * s.radius + s.spine * (glm::dot(way, s.spine) < 0 ? -1.f : 1.f)));
    }
    return points;
}

} // namespace

std::vector<vec3> spriteShadows(Scene& scene, const vec2& from, float range) {
    std::vector<vec3> out;
    scene.forEach<TilemapComponent>([&](Entity& e, TilemapComponent& map) { behindTiles(e, map, from, range, out); });
    scene.forEach<SpriteComponent>([&](Entity& e, SpriteComponent& sprite) {
        if (!sprite.castShadows) return;
        const auto points = outline(scene, e);
        vec2 middle(0);
        for (const vec2& p : points) middle += p / float(points.size());
        float size = 0;
        for (const vec2& p : points) size = std::max(size, glm::distance(p, middle));
        if (!(glm::distance(from, middle) < range + size)) return;
        const size_t before = out.size();
        size_t dark = 0;
        for (size_t i = 0; i < points.size(); ++i) {
            const vec2 &a = points[i], &b = points[(i + 1) % points.size()];
            if (a == b || !atTheBack(from, a, b, middle)) continue;
            darken(out, from, a, b);
            ++dark;
        }
        if (dark == points.size()) out.resize(before); // the light is inside
    });
    return out;
}

} // namespace vke
