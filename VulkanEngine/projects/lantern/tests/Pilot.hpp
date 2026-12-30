#pragma once
#include <vke/Test.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <queue>
#include <string>
#include <vector>

// Finds a way between the hedges and says which of the four direction keys a person would hold.
// It never touches the game: it reads the hedges from the scene and the place of the moth.
class Pilot {
public:
    using Cell = std::pair<int, int>;               // on a grid of half units

    explicit Pilot(vke::Entity& hedges) {
        rows_ = hedges.get<vke::TilemapComponent>()->rows;
        origin_ = hedges.worldPosition();
    }

    bool plan(glm::vec3 from, glm::vec3 to) {
        path_.clear();
        const Cell start = free(from), goal = free(to);
        std::map<Cell, float> cost{{start, 0}};
        std::map<Cell, Cell> before;
        std::priority_queue<std::pair<float, Cell>, std::vector<std::pair<float, Cell>>, std::greater<>> open;
        open.push({0, start});
        while (!open.empty()) {
            const auto [d, at] = open.top();
            open.pop();
            if (at == goal) break;
            if (d > cost[at]) continue;
            for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) {
                const Cell next{at.first + dx, at.second + dy};
                if ((!dx && !dy) || !clear(next) || !clear({at.first + dx, at.second}) || !clear({at.first, at.second + dy})) continue;
                const float sum = d + std::hypot(float(dx), float(dy)) * (tight(next) ? 1.6f : 1.f);
                if (const auto known = cost.find(next); known != cost.end() && known->second <= sum) continue;
                cost[next] = sum;
                before[next] = at;
                open.push({sum, next});
            }
        }
        if (!cost.count(goal)) return false;
        for (Cell at = goal; at != start; at = before[at]) path_.push_back(point(at));
        std::reverse(path_.begin(), path_.end());
        path_.push_back({to.x, to.y});
        return true;
    }

    // -1, 0 or 1 for each axis, as with keys.
    glm::ivec2 keys(glm::vec3 here) {
        const glm::vec2 at{here.x, here.y};
        while (path_.size() > 1 && glm::distance(at, path_.front()) < 0.45f) path_.erase(path_.begin());
        if (path_.empty()) return {0, 0};
        const glm::vec2 d = path_.front() - at;
        const float reach = std::max(std::abs(d.x), std::abs(d.y));
        auto key = [&](float v) { return std::abs(v) > 0.12f && std::abs(v) > reach * 0.4f ? (v > 0 ? 1 : -1) : 0; };
        return {key(d.x), key(d.y)};
    }

private:
    bool solid(float x, float y) const {
        const int c = int(std::floor(x - origin_.x + 0.5f)), r = int(std::floor(origin_.y - y + 0.5f));
        return r >= 0 && (r >= int(rows_.size()) || c < 0 || c >= int(rows_[r].size()) || rows_[r][c] == '#');
    }
    bool room(Cell c, float radius) const {
        const glm::vec2 p = point(c);
        for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y)
            if (solid(p.x + x * radius, p.y + y * radius)) return false;
        return true;
    }
    bool clear(Cell c) const { return std::abs(c.first) < 34 && std::abs(c.second) < 22 && room(c, 0.45f); }
    bool tight(Cell c) const { return !room(c, 0.9f); }
    static glm::vec2 point(Cell c) { return {c.first * 0.5f, c.second * 0.5f}; }
    Cell free(glm::vec3 p) const {
        const Cell middle{int(std::lround(p.x * 2)), int(std::lround(p.y * 2))};
        Cell best = middle;
        float distance = 1e9f;
        for (int dx = -3; dx <= 3; ++dx) for (int dy = -3; dy <= 3; ++dy) {
            const Cell c{middle.first + dx, middle.second + dy};
            const float d = glm::distance(point(c), glm::vec2(p.x, p.y));
            if (d < distance && clear(c)) distance = d, best = c;
        }
        return best;
    }
    std::vector<std::string> rows_;
    glm::vec3 origin_{0};
    std::vector<glm::vec2> path_;
};
