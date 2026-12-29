#include "SceneHistory.hpp"
#include "TransformTool.hpp"

#include "Check.hpp"

#include <cmath>

int main() {
    SceneHistory edits;
    edits.reset({"A", {0}});
    edits.select({1});
    check(!edits.canUndo() && !edits.dirty(), "Selection should not dirty a scene");
    edits.commit({"B", {2}});
    check(edits.dirty() && edits.canUndo() && !edits.canRedo(), "Commit");
    edits.markSaved();
    check(edits.target(false).selection == std::vector<uint64_t>{1}, "Restore previous selection");
    edits.advance(false);
    check(edits.dirty() && edits.canRedo(), "Undo away from save point");
    edits.commit({"A", {2}});
    check(edits.canRedo(), "Unchanged edits preserve redo");
    edits.advance(true);
    check(!edits.dirty(), "Redo to saved state");
    edits.advance(false);
    edits.commit({"C", {1}});
    check(!edits.canRedo() && edits.dirty(), "New branch invalidates redo");
    for (int i = 0; i < 100; ++i) edits.commit({std::to_string(i), {uint64_t(i)}});
    int count = 0;
    while (edits.canUndo()) {
        edits.advance(false);
        ++count;
    }
    check(count == 64, "Bounded history");
    edits.reset({"D", {}});
    check(!edits.dirty() && !edits.canUndo() && !edits.canRedo(), "Scene switch clears history");

    vke::Transform sprite;
    sprite.position = {2, 3, 0};
    sprite.rotation.z = 90;
    sprite.scale = {-4, 1, 1};
    check(view::hitSprite({2, 4.8f}, sprite.flat().matrix()), "Rotated mirrored sprite hit");
    check(!view::hitSprite({3, 3}, sprite.flat().matrix()), "Rotated mirrored sprite miss");

    using glm::vec3;
    using view::intersectBox;
    check(intersectBox({0, 0, 3}, {0, 0, -10}, vec3(-1), vec3(1), 1) == .2f, "Non-unit ray");
    check(intersectBox({0, 0, 3}, {0, 0, -10}, vec3(-1), vec3(1), .1f) == .1f, "Keep nearer hit");
    check(intersectBox({2, 0, 3}, {0, 0, -10}, vec3(-1), vec3(1), 1) == 1, "Parallel miss");
    check(intersectBox({0, 2, 0}, {0, -4, 0}, {-1, 0, -1}, {1, 0, 1}, 1) == .5f, "Flat plane");
    check(view::intersectSphere({.45f, .45f, 3}, {0, 0, -10}, 1) == 1, "Miss a sphere at its box corner");
    check(view::intersectSphere({0, 0, 3}, {0, 0, -10}, 1) == .25f, "Sphere hit");
    // Picking an imported mesh has to agree with its surface, not its box.
    const std::vector<vec3> points{{-1, -1, 0}, {1, -1, 0}, {-1, 1, 0}, {-1, -1, -5}, {1, -1, -5}, {-1, 1, -5}};
    const std::vector<uint32_t> indices{3, 4, 5, 0, 2, 1};
    check(std::abs(view::intersectTriangles({-.5f, -.5f, 3}, {0, 0, -10}, points, indices, 1) - .3f) < 1e-5f, "Nearest triangle, either side");
    check(view::intersectTriangles({.5f, .5f, 3}, {0, 0, -10}, points, indices, 1) == 1, "Miss beside the triangle");
    check(view::intersectTriangles({-.5f, -.5f, -9}, {0, 0, -10}, points, indices, 1) == 1, "Nothing behind the camera");
    check(view::snapped(.74f, .5f) == .5f && view::snapped(-22, 15) == -15 && view::snapped(3.3f, 0) == 3.3f, "Snap");

    for (float units : {.0001f, .01f, .1f, 1.f, 100.f}) {
        const float spacing = view::gridStep(units) / units;
        check(spacing >= 40 && spacing <= 80, "Grid density");
    }

    // Handles act on a group, including below a rotated and mirrored parent.
    vke::Scene scene;
    auto& parent = scene.createEntity("Parent");
    auto& child = scene.createEntity("Child");
    auto& other = scene.createEntity("Other");
    parent.transform().rotation = {0, 90, 0};
    parent.transform().scale = {-2, 2, 2};
    child.transform().position = {1, 0, 0};
    other.transform().position = {4, 0, 0};
    scene.setParent(child, &parent, false);
    Selection selection;
    selection.add(child.id());
    selection.add(other.id());
    TransformGroup group;
    group.begin(scene, selection, false);
    const vec3 childStart = child.worldPosition(), pivot = group.pivot;
    auto near = [](vec3 a, vec3 b) { return glm::length(a - b) < 1e-4f; };
    check(near(pivot, (childStart + vec3(4, 0, 0)) * .5f), "Shared pivot");
    group.move(scene, {0, 3, 0});
    check(near(child.worldPosition(), childStart + vec3(0, 3, 0)) && near(other.worldPosition(), {4, 3, 0}), "Move in world space");
    const glm::mat4 before = (group.restore(scene), child.worldMatrix());
    group.rotate(scene, {0, 1, 0}, 40);
    const glm::mat4 turn = glm::translate(glm::mat4(1), pivot) * glm::rotate(glm::mat4(1), glm::radians(40.f), {0, 1, 0}) *
                           glm::translate(glm::mat4(1), -pivot);
    const glm::mat4 expected = turn * before, actual = child.worldMatrix();
    for (int c = 0; c < 4; ++c) check(near(vec3(actual[c]), vec3(expected[c])), "Rotate below a mirrored parent");
    group.scale(scene, vec3(2));
    check(near(child.transform().scale, vec3(2)) && near(other.worldPosition(), pivot + (vec3(4, 0, 0) - pivot) * 2.f), "Scale from the start pose");
    group.restore(scene);
    check(child.worldMatrix() == before, "Restore exactly");
    selection.add(parent.id());
    check(selection.topLevel(scene).size() == 2 && selection.active() == parent.id(), "Skip children of selected parents");
    return failures ? 1 : 0;
}
