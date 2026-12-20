#include "SceneHistory.hpp"
#include "ViewportMath.hpp"

#include <cmath>
#include <iostream>

namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (value) return;
    std::cerr << message << '\n';
    ++failures;
}
}

int main() {
    SceneHistory edits;
    edits.reset({"A", 0});
    edits.select(1);
    check(!edits.canUndo() && !edits.dirty(), "Selection should not dirty a scene");
    edits.commit({"B", 2});
    check(edits.dirty() && edits.canUndo() && !edits.canRedo(), "Commit");
    edits.markSaved();
    check(edits.target(false).selection == 1, "Restore previous selection");
    edits.advance(false);
    check(edits.dirty() && edits.canRedo(), "Undo away from save point");
    edits.commit({"A", 2});
    check(edits.canRedo(), "Unchanged edits preserve redo");
    edits.advance(true);
    check(!edits.dirty(), "Redo to saved state");
    edits.advance(false);
    edits.commit({"C", 1});
    check(!edits.canRedo() && edits.dirty(), "New branch invalidates redo");
    for (int i = 0; i < 100; ++i) edits.commit({std::to_string(i), i});
    int count = 0;
    while (edits.canUndo()) {
        edits.advance(false);
        ++count;
    }
    check(count == 64, "Bounded history");
    edits.reset({"D", -1});
    check(!edits.dirty() && !edits.canUndo() && !edits.canRedo(), "Scene switch clears history");

    vke::Transform sprite;
    sprite.position = {2, 3, 0};
    sprite.rotation.z = 90;
    sprite.scale = {-4, 1, 1};
    check(view::hitSprite({2, 4.8f}, sprite), "Rotated mirrored sprite hit");
    check(!view::hitSprite({3, 3}, sprite), "Rotated mirrored sprite miss");

    using glm::vec3;
    using view::intersectBox;
    check(intersectBox({0, 0, 3}, {0, 0, -10}, vec3(-1), vec3(1), 1) == .2f, "Non-unit ray");
    check(intersectBox({0, 0, 3}, {0, 0, -10}, vec3(-1), vec3(1), .1f) == .1f, "Keep nearer hit");
    check(intersectBox({2, 0, 3}, {0, 0, -10}, vec3(-1), vec3(1), 1) == 1, "Parallel miss");
    check(intersectBox({0, 2, 0}, {0, -4, 0}, {-1, 0, -1}, {1, 0, 1}, 1) == .5f, "Flat plane");
    check(view::intersectSphere({.45f, .45f, 3}, {0, 0, -10}, 1) == 1, "Miss a sphere at its box corner");
    check(view::intersectSphere({0, 0, 3}, {0, 0, -10}, 1) == .25f, "Sphere hit");
    for (float units : {.0001f, .01f, .1f, 1.f, 100.f}) {
        const float spacing = view::gridStep(units) / units;
        check(spacing >= 40 && spacing <= 80, "Grid density");
    }
    return failures ? 1 : 0;
}
