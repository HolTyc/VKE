#pragma once

// The ground of a level as places on a grid, worked out where it is needed.

#include "Shapes.hpp"
#include "vke/Navigation.hpp"

#include <cstdint>
#include <unordered_map>

namespace vke {

// What does not move in a scene, taken apart into convex shapes.
struct Solids {
    std::vector<shapes::Shape> shapes;
    std::vector<Entity*> owners;
    BoxTree tree;

    void add(const shapes::Placed& collider);
    void finish(); // after the last add
    // Does the shape fit there? Touching is fine.
    bool free(const shapes::Shape& shape) const;
    // The part of a way that is free, from 0 to 1.
    float sweep(const shapes::Shape& shape, const glm::vec3& way) const;
};
Solids staticSolids(Scene& scene);

class NavGrid {
public:
    struct Place {
        int x, z;           // column
        float y;
        glm::vec3 normal;
        int next[8];        // neighbours: +x, -x, +z, -z and the diagonals between; -1 = none
        bool linked = false, rim = false; // rim: beside a wall or a drop
        // of the search that last came by
        uint32_t search = 0;
        int from = -1;
        float cost = 0;
        bool done = false;
    };

    NavGrid(Solids solids, const NavShape& shape);

    const NavShape shape;
    const float cell; // the distance between columns
    const Solids solids;

    // Places in a column, highest first.
    std::pair<int, int> column(int x, int z); // first and count
    Place& place(int i) { return places_[i]; }
    glm::vec3 position(int i) const { return {(places_[i].x + .5f) * cell, places_[i].y, (places_[i].z + .5f) * cell}; }
    const int* neighbours(int i); // Place::next of a linked place
    // Where somebody at `at` stands, up to `reach` to the side. -1 = nowhere.
    int find(const glm::vec3& at, float reach);
    // The body of the walker with its feet at a position, without the part
    // that climbs steps.
    shapes::Shape body(const glm::vec3& feet) const;

    NavPath path(const glm::vec3& from, const glm::vec3& to);

private:
    bool straight(int from, int to, bool rims);

    std::vector<Place> places_;
    std::unordered_map<uint64_t, std::pair<int, int>> columns_;
    uint32_t search_ = 0;
};

} // namespace vke
