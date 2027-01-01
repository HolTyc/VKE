#include "Check.hpp"
#include "EditorDriver.hpp"
#include "Recovery.hpp"

#include <vke/File.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <cstring>
#include <map>
#include <tuple>
#include <utility>

namespace fs = std::filesystem;
using glm::vec2, glm::vec3;

namespace {
bool near(float a, float b, float tolerance = .06f) { return std::abs(a - b) <= tolerance; }
bool near(const vec3& a, const vec3& b, float tolerance = .06f) { return glm::length(a - b) <= tolerance; }

// ---- milestone 1: transforms and selection ------------------------------------
void transform(const fs::path& dir) {
    EditorDriver editor(EditorDriver::project(dir, "flat", "basic2d"));
    auto pos = [&](const char* name) { return editor.entity(name).transform().position; };
    auto spin = [&](const char* name) { return editor.entity(name).transform().rotation.z; };

    // Pick a rotated sprite near its corner, then drag it directly.
    editor.click(editor.at(editor.entity("Spinner")));
    check(editor.selection().active() == editor.entity("Spinner").id(), "Click selects a sprite");
    const vec3 start = pos("Spinner");
    editor.drag(editor.at(start), editor.at(start + vec3(1, 1, 0)));
    check(near(pos("Spinner"), start + vec3(1, 1, 0)), "Drag a sprite");
    check(spin("Spinner") == 35 && editor.dirty(), "Moving keeps rotation");
    editor.undo();
    check(pos("Spinner") == start && !editor.dirty(), "Undo returns to the saved scene");

    // Two sprites, one rotation, one undo step.
    editor.click(editor.at(editor.entity("Player")));
    editor.hold(ImGuiMod_Shift, true);
    editor.click(editor.at(editor.entity("Spinner")));
    editor.hold(ImGuiMod_Shift, false);
    check(editor.selection().ids().size() == 2, "Shift-click adds to the selection");
    editor.key(ImGuiKey_E);
    check(editor.viewport().tool == Tool::Rotate, "E selects the rotate tool");
    editor.shot("rotate-2d");
    const vec3 player = pos("Player"), spinner = pos("Spinner");
    const vec3 pivot = (player + spinner) * .5f;
    const vec2 center = editor.at(pivot);
    // A quarter turn counterclockwise, from the right of the ring to its top.
    editor.moveTo(center + vec2(74, 0));
    editor.button(true);
    for (int i = 1; i <= 30; ++i) {
        const float a = glm::radians(3.f * i);
        editor.moveTo(center + vec2(std::cos(a), -std::sin(a)) * 74.f);
    }
    editor.shot("rotating-2d");
    editor.button(false);
    editor.frames(2);
    check(near(spin("Player"), 90, 1.5f) && near(spin("Spinner"), 125, 1.5f), "Rotate both sprites");
    check(near(pos("Player"), pivot + vec3(-(player - pivot).y, (player - pivot).x, 0)), "around their shared center");
    editor.undo();
    check(pos("Player") == player && pos("Spinner") == spinner && spin("Player") == 0 && spin("Spinner") == 35,
          "One undo restores the whole group");
    check(!editor.history().canUndo() && editor.selection().ids().size() == 2, "It was one step and kept the selection");
    editor.redo();
    check(near(spin("Player"), 90, 1.5f) && near(spin("Spinner"), 125, 1.5f), "Redo");
    editor.undo();

    // Snapped rotation and a cancelled drag.
    editor.viewport().snap.rotate = 45;
    editor.hold(ImGuiMod_Ctrl, true);
    editor.drag(center + vec2(74, 0), center + vec2(60, -50));
    editor.hold(ImGuiMod_Ctrl, false);
    check(near(spin("Player"), 45, .01f), "Ctrl snaps to the chosen step");
    editor.undo();
    editor.drag(center + vec2(74, 0), center + vec2(0, -74), false);
    check(spin("Player") > 30, "Rotating");
    editor.key(ImGuiKey_Escape);
    editor.button(false);
    editor.frames(2);
    check(spin("Player") == 0 && pos("Player") == player && !editor.dirty(), "Esc cancels a drag");

    // Scale one sprite along its own axis.
    editor.key(ImGuiKey_R);
    editor.click(editor.at({2.5f, -.85f, 0}));
    check(editor.selection().active() == editor.entity("Platform").id(), "Select the platform");
    const vec2 platform = editor.at(editor.entity("Platform"));
    editor.shot("scale-2d");
    editor.drag(platform + vec2(60, 0), platform + vec2(127, 0));
    check(near(editor.entity("Platform").transform().scale, {12, .2f, 1}, .3f), "Scale along one axis");
    editor.undo();

    // A click on one of several selected sprites narrows the selection.
    editor.key(ImGuiKey_W);
    editor.key(ImGuiKey_A, ImGuiMod_Ctrl);
    check(editor.selection().ids().size() == 4, "Select all");
    editor.click(editor.at(editor.entity("Player")));
    check(editor.selection().ids() == std::vector{editor.entity("Player").id()}, "Click narrows the selection");
    check(!editor.dirty(), "Selecting is not an edit");
}

void transform3D(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "deep", "basic3d");
    // An L of two triangles: most of its bounding box is empty.
    std::string error;
    vke::writeFileAtomic(project / "assets/corner.obj",
                         "v 0 0 0\nv 1 0 0\nv 0 4 0\nv 4 0 0\nv 4 0.2 0\nf 1 2 3\nf 1 4 5\n", error);
    EditorDriver editor(project);
    auto& cube = editor.entity("Spinning Cube");
    editor.click(editor.at(cube));
    check(editor.selection().active() == cube.id(), "Click selects a mesh");
    const vec3 start = cube.transform().position;
    const vec2 center = editor.at(start);
    auto direction = [&](vec3 axis) { return glm::normalize(editor.at(start + axis * .1f) - center); };
    editor.shot("move-3d");
    editor.drag(center + direction({1, 0, 0}) * 50.f, center + direction({1, 0, 0}) * 150.f);
    const vec3 moved = editor.entity("Spinning Cube").transform().position;
    check(moved.x > start.x + .3f && moved.y == start.y && moved.z == start.z, "Move along one axis");
    editor.undo();

    // Local handles follow the object.
    editor.entity("Spinning Cube").transform().rotation = {0, 30, 0};
    editor.commit();
    editor.key(ImGuiKey_X);
    editor.frames(2);
    const vec3 x = editor.entity("Spinning Cube").transform().right();
    editor.drag(center + direction(x) * 50.f, center + direction(x) * 120.f);
    const vec3 offset = editor.entity("Spinning Cube").transform().position - start;
    check(glm::length(offset) > .2f && glm::length(glm::cross(offset, x)) < .02f, "Move along a local axis");
    editor.key(ImGuiKey_X);
    editor.undo();

    // Rotate around Y by its ring. The front of the ring is towards the camera.
    editor.key(ImGuiKey_E);
    editor.frames(2);
    const vec3 eye = editor.scene().findByName("__EditorCamera")->transform().position;
    vec3 front = eye - start;
    front.y = 0;
    front = glm::normalize(front);
    const float units = 2 * glm::dot(start - eye, editor.scene().findByName("__EditorCamera")->transform().forward()) *
                        std::tan(glm::radians(30.f)) / editor.viewport().size.y;
    auto onRing = [&](float degrees) {
        return editor.at(start + glm::mat3(glm::rotate(glm::mat4(1), glm::radians(degrees), {0, 1, 0})) * front * 74.f * units);
    };
    editor.moveTo(onRing(0));
    editor.shot("rotate-3d");
    editor.button(true);
    for (int i = 1; i <= 20; ++i) editor.moveTo(onRing(2.f * i));
    editor.button(false);
    editor.frames(2);
    const vec3 turned = editor.entity("Spinning Cube").transform().rotation;
    // The mouse moves in whole pixels, worth about a degree each on this ring.
    check(near(turned, {0, 70, 0}, 3), "Rotate around one ring");
    editor.undo();

    // Triangles decide, not the bounding box.
    editor.addAsset("assets/corner.obj");
    auto& corner = editor.entity("corner");
    corner.transform().position = {-2, 1.5f, 1};
    corner.transform().scale = vec3(.5f);
    editor.commit();
    const uint32_t id = corner.id();
    editor.click(editor.at({-1.9f, 1.8f, 1}));
    check(editor.selection().active() == id, "Click a triangle");
    editor.click(editor.at({-.5f, 3.2f, 1}));
    check(editor.selection().active() != id, "Click beside it, inside the bounding box");
}

// ---- milestone 1: saving and recovery -------------------------------------------
void recoverySuite(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "crash", "basic2d");
    std::string saved, text;
    vke::readFile(project / "scenes/main.scene", saved);

    // Edit, then die without any cleanup, like a crash would.
    if (const pid_t child = fork(); child == 0) {
        EditorDriver editor(project);
        editor.click(editor.at(editor.entity("Player")));
        editor.drag(editor.at(editor.entity("Player")), editor.at(vec3(-1, 2, 0)));
        editor.frames(120); // two seconds of idle time
        _exit(editor.dirty() ? 0 : 1);
    } else {
        int status = 0;
        waitpid(child, &status, 0);
        check(WIFEXITED(status) && WEXITSTATUS(status) == 0, "Edit before the crash");
    }
    check(vke::readFile(project / "scenes/main.scene", text) && text == saved, "The scene file is untouched");
    check(recovery::scenes(project) == std::vector<fs::path>{"scenes/main.scene"}, "A recovery copy exists");
    {
        EditorDriver editor(project);
        check(!editor.recovered().empty(), "The next session offers it");
        editor.shot("recover");
        check(near(editor.entity("Player").transform().position, {-1.6f, 0, 0}), "The saved scene is shown first");
        editor.clickModal("Recover changes", 70); // Restore
        check(near(editor.entity("Player").transform().position, {-1, 2, 0}, .1f), "Restore the changes");
        check(editor.dirty() && editor.recovered().empty(), "Restored changes are unsaved");
        editor.undo();
        check(near(editor.entity("Player").transform().position, {-1.6f, 0, 0}) && !editor.dirty(), "Undo the recovery");
        check(recovery::scenes(project).empty(), "Nothing to recover without changes");
        editor.redo();
        check(!recovery::scenes(project).empty(), "Redo brings the copy back");
        editor.save();
        check(!editor.dirty() && recovery::scenes(project).empty(), "Saving removes the copy");
        // Starting Play stores pending edits first, since scripts can crash.
        editor.entity("Player").transform().position.x = 7;
        editor.commit();
        editor.key(ImGuiKey_F5);
        check(editor.playing() && !recovery::scenes(project).empty(), "Play writes a recovery copy");
        editor->close();
    }
    {
        EditorDriver editor(project);
        editor.clickModal("Recover changes", 190); // Discard
        check(editor.recovered().empty() && !editor.dirty() && recovery::scenes(project).empty(), "Discard the copy");
        check(near(editor.entity("Player").transform().position, {-1, 2, 0}, .1f), "Keep the saved scene");

        // A save that cannot be written stays unsaved and says why.
        fs::permissions(project / "scenes/main.scene", fs::perms::owner_read);
        editor.entity("Player").transform().position.x = 3;
        editor.commit();
        editor.save();
        check(editor.dirty() && editor.errorMessage().find("Save failed") != std::string::npos, "Report a failed save");
        fs::permissions(project / "scenes/main.scene", fs::perms::owner_write, fs::perm_options::add);
        editor.save();
        check(!editor.dirty(), "Save once it is possible");
    }
    check(recovery::sceneFor(recovery::fileFor("/p", "a%2Fb/c d.scene")) == "a%2Fb/c d.scene", "Escape scene paths");
}

// ---- milestone 2: hierarchy --------------------------------------------------------
void hierarchy(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "tree", "basic2d");
    std::string saved;
    {
        EditorDriver editor(project);
        const vec3 spinner = editor.entity("Spinner").worldPosition();
        editor.drag(editor.row("Spinner"), editor.row("Player"));
        check(editor.entity("Spinner").parent() == &editor.entity("Player"), "Drop an entity on another");
        check(near(editor.entity("Spinner").worldPosition(), spinner, 1e-3f), "It stays in place");
        editor.shot("hierarchy");

        editor.click(editor.row("Player"));
        editor.drag(editor.at(editor.entity("Player")), editor.at(editor.entity("Player")) + vec2(0, -100));
        check(editor.entity("Spinner").worldPosition().y > spinner.y + .5f, "Children follow a dragged parent");
        editor.undo();

        editor.drag(editor.row("Player"), editor.row("Spinner"));
        check(!editor.entity("Player").parent() && editor.entity("Spinner").parent(), "Reject a cycle");
        check(editor.console().find("below itself") != std::string::npos, "and explain it");

        editor.click(editor.row("Player"));
        editor.key(ImGuiKey_D, ImGuiMod_Ctrl);
        check(editor.scene().entities().size() == 7, "Duplicate includes children");
        editor.key(ImGuiKey_Delete);
        check(editor.scene().entities().size() == 5, "Delete includes children");
        editor.click(editor.row("Player"));
        editor.key(ImGuiKey_C, ImGuiMod_Ctrl);
        editor.key(ImGuiKey_V, ImGuiMod_Ctrl);
        check(editor.scene().entities().size() == 7, "Copy and paste");
        editor.undo();

        // The box beside the name switches the player and its child off.
        editor.click(editor.row("Player"));
        const vec2 box = editor.panel("##properties", 14, 14);
        editor.click(box);
        check(!editor.entity("Player").activeSelf() && !editor.entity("Spinner").active() && editor.entity("Spinner").activeSelf(),
              "Switch an entity off with what is below it");
        editor.shot("switched-off");
        editor.selection().clear();
        editor.frames(2);
        editor.click(editor.at(editor.entity("Player")));
        check(editor.selection().active() != editor.entity("Player").id(), "It cannot be clicked in the scene");
        editor.undo();
        check(editor.entity("Spinner").active() && editor.entity("Player").activeSelf(), "Undo switches it on");
        editor.redo();
        editor.click(editor.row("Player"));
        editor.click(box);
        check(editor.entity("Spinner").active(), "and so does the box");
        editor.save();
        saved = editor.serializer().serialize();

        // Play works on a copy, hierarchy included.
        editor.key(ImGuiKey_F5);
        editor.frames(30);
        check(editor.entity("Spinner").transform().rotation.z != 35, "Scripts run in Play");
        editor.clickStop();
        check(!editor.playing() && editor.serializer().serialize() == saved, "Stop restores everything");
    }
    EditorDriver editor(project);
    check(editor.serializer().serialize() == saved, "Reopening restores ids and parents");
    check(!editor.dirty(), "Opening is not an edit");
}

// ---- milestone 2: prefabs ------------------------------------------------------------
void prefab(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "prefabs", "basic2d");
    EditorDriver editor(project);
    editor.drag(editor.row("Spinner"), editor.row("Player"));
    editor.click(editor.row("Player"));
    editor.createPrefab();
    editor.frames(2);
    check(fs::exists(project / "prefabs/Player.prefab"), "Create a prefab file");
    check(editor.entity("Player").has<vke::PrefabLink>() && editor.entity("Spinner").has<vke::PrefabLink>(),
          "The original becomes an instance");
    editor.addAsset("prefabs/Player.prefab");
    editor.frames(2);
    auto instance = [&]() -> vke::Entity& { return *editor.scene().find(editor.selection().active()); };
    check(instance().name == "Player" && instance().children().size() == 1, "Add another instance");
    editor.shot("prefab");
    for (const auto& change : editor.serializer().overrides(instance()))
        check(change.placement, "A new instance has no overrides");

    // Change one instance through its live script and see it in the file.
    instance().transform().position = {1, 2, 0};
    instance().children().at(0)->get<vke::SpriteComponent>()->layer = 9;
    editor.commit();
    editor.save();
    std::string text;
    vke::readFile(project / "scenes/main.scene", text);
    check(text.find("\"layer\": 9") != std::string::npos && text.find("\"color\": [") == text.rfind("\"color\": ["),
          "The scene stores only overrides");
    editor.shot("prefab-override");

    // Edit the prefab itself, then come back.
    editor.openScene("prefabs/Player.prefab");
    check(editor.currentScene() == "prefabs/Player.prefab" && editor.scene().entities().size() == 3, "Open a prefab");
    editor.entity("Player").get<vke::SpriteComponent>()->color = {1, 0, 0, 1};
    editor.commit();
    editor.shot("prefab-edit");
    editor.save();
    editor.openScene("scenes/main.scene");
    int red = 0, ninth = 0;
    editor.scene().forEach<vke::SpriteComponent>([&](vke::Entity&, vke::SpriteComponent& s) {
        red += s.color == glm::vec4(1, 0, 0, 1);
        ninth += s.layer == 9;
    });
    check(red == 2 && ninth == 1, "Every instance follows, overrides stay");

    // An extra top-level entity would make the prefab unusable.
    editor.openScene("prefabs/Player.prefab");
    editor.scene().createEntity("Second root");
    editor.commit();
    editor.save();
    check(editor.dirty() && editor.errorMessage().find("exactly one") != std::string::npos, "Refuse a second root");
}

// ---- milestone 3: assets -----------------------------------------------------------
// A red and white checkerboard.
void writeImage(const fs::path& path, int size) {
    std::string data(18, '\0');
    data[2] = 2; // uncompressed color TGA
    data[12] = data[14] = char(size & 255);
    data[13] = data[15] = char(size >> 8);
    data[16] = 24;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) data += (x / 8 + y / 8) % 2 ? "\xff\xff\xff" : std::string("\0\0\xff", 3);
    fs::create_directories(path.parent_path());
    std::string error;
    check(vke::writeFileAtomic(path, data, error), "Write a test image");
}

void assets(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "assets3d", "basic3d");
    fs::create_directories(project / "assets/people");
    fs::copy_file(VKE_TEST_MODEL, project / "assets/people/Knight.glb");
    writeImage(project / "assets/checker.tga", 64);
    std::string saved;
    glm::vec3 placed;
    {
        EditorDriver editor(project);
        // Drag the model from the Project panel onto the ground.
        editor.showFolder("assets/people");
        const vec3 spot(-1.5f, 0, 1.5f);
        editor.drag(editor.file("Knight.glb"), editor.at(spot));
        auto& knight = editor.entity("Knight");
        auto* animated = knight.get<vke::SkinnedMeshRendererComponent>();
        check(animated && animated->model && animated->model->clips().size() > 5, "Add a rigged model with its clips");
        if (!animated) return;
        placed = knight.transform().position;
        check(near(placed, spot - vec3(0, animated->model->boundsMin().y, 0), .1f), "where it was dropped");
        check(animated->model->clips()[animated->clip].name == "Idle", "Start with the idle clip");
        const auto plain = editor.pixels(dir / "plain.ppm");

        // Drop an image on it.
        editor.showFolder("assets");
        for (int i = 0; i < 200 && !editor.thumbnail("assets/checker.tga"); ++i) editor.frames(1);
        check(editor.thumbnail("assets/checker.tga"), "Preview an image");
        editor.drag(editor.file("checker.tga"), editor.at(placed + vec3(0, 1, 0)));
        animated = editor.entity("Knight").get<vke::SkinnedMeshRendererComponent>();
        check(animated->material.texture && animated->material.texturePath == "assets/checker.tga",
              "Dropping an image sets the texture");
        animated->material.uvScale = 3;
        animated->play(animated->model->clipIndex("Walking_A"));
        editor.commit();
        editor.shot("assets");
        check(editor.pixels(dir / "textured.ppm") != plain, "The texture is visible");
        editor.save();
        saved = editor.serializer().serialize();
        check(editor.usersOf("assets/checker.tga") == std::vector<fs::path>{"scenes/main.scene"}, "Find users of a file");
    }
    {
        EditorDriver editor(project);
        check(editor.serializer().serialize() == saved, "Everything survives a restart");
        auto* animated = editor.entity("Knight").get<vke::SkinnedMeshRendererComponent>();
        check(animated->model && animated->model->clips()[animated->clip].name == "Walking_A" &&
                  animated->material.texture && animated->material.uvScale == 3,
              "Model, clip, texture and tiling are loaded");

        editor.key(ImGuiKey_F5);
        const auto first = editor.pixels(dir / "a.ppm");
        const float time = editor.entity("Knight").get<vke::SkinnedMeshRendererComponent>()->time;
        editor.shot("assets-play");
        editor.frames(12);
        check(editor.entity("Knight").get<vke::SkinnedMeshRendererComponent>()->time > time, "The clip runs in Play");
        check(editor.pixels(dir / "b.ppm") != first, "and moves the character");
        editor.clickStop();
        check(!editor.playing() && editor.serializer().serialize() == saved, "Stop restores the scene");

        // Move files around with an unsaved change and history in place.
        editor.entity("Knight").transform().position.x = 1;
        editor.commit();
        editor.renameFile("assets/people", "assets/characters");
        editor.renameFile("assets/checker.tga", "assets/characters/cloth.tga");
        auto loaded = [&] {
            auto* smr = editor.entity("Knight").get<vke::SkinnedMeshRendererComponent>();
            return smr->model && smr->material.texture && smr->modelPath == "assets/characters/Knight.glb" &&
                   smr->material.texturePath == "assets/characters/cloth.tga";
        };
        check(loaded() && editor.entity("Knight").transform().position.x == 1, "References follow renamed files");
        check(editor.dirty(), "Unsaved changes stay unsaved");
        editor.undo();
        check(loaded() && !editor.dirty(), "Undo reaches the saved scene with the new names");
        std::string text;
        vke::readFile(project / "scenes/main.scene", text);
        check(text.find("assets/characters/cloth.tga") != std::string::npos && text.find("people") == std::string::npos,
              "The scene file was updated");
        editor.renameFile("scenes/main.scene", "scenes/town.scene");
        check(editor.currentScene() == "scenes/town.scene", "The open scene can be renamed");
    }
    fs::remove(project / "assets/characters/cloth.tga");
    fs::remove(project / "assets/characters/Knight.glb");
    {
        EditorDriver editor(project);
        check(editor.currentScene() == "scenes/town.scene", "The project opens its renamed main scene");
        check(editor.console().find("assets/characters/Knight.glb") != std::string::npos &&
                  editor.console().find("assets/characters/cloth.tga") != std::string::npos,
              "Report missing files");
        editor.click(editor.row("Knight"));
        editor.shot("assets-missing");
        editor.entity("Knight").name = "Ghost";
        editor.commit();
        editor.save();
        std::string text;
        vke::readFile(project / "scenes/town.scene", text);
        check(text.find("assets/characters/Knight.glb") != std::string::npos && text.find("Walking_A") != std::string::npos,
              "Saving keeps references to missing files");
    }
}

void assets2D(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "assets2d", "basic2d");
    // More images than the renderer can hold at once.
    for (int i = 0; i < 80; ++i) writeImage(project / ("assets/many/" + std::to_string(i) + ".tga"), 16);
    EditorDriver editor(project);
    editor.showFolder("assets/many");
    editor.drag(editor.file("0.tga"), editor.at({2, 2, 0}));
    check(near(editor.entity("0").transform().position, {2, 2, 0}), "Drop an image to create a sprite");
    auto& sprite = *editor.entity("0").get<vke::SpriteComponent>();
    for (int i = 0; i < 80; ++i) {
        sprite.texture.reset();
        sprite.texture = editor->renderer().loadTexture("assets/many/" + std::to_string(i) + ".tga");
        editor.frames(1);
    }
    check(sprite.texture != nullptr, "Unused textures make room for new ones");
    editor.shot("assets-2d");

    // A hedge whose tiles come from a sheet, and a lamp in front of it.
    auto& hedge = editor.scene().createEntity("Hedge");
    hedge.transform().position = {-3, 1, 0};
    auto& map = hedge.add<vke::TilemapComponent>();
    map.rows = {"##.##", "#...#"};
    auto& tile = map.legend["#"];
    tile = {{.5f, .9f, .5f, 1}, true};
    tile.texturePath = "assets/many/0.tga";
    tile.columns = tile.rows = 2;
    tile.frame = 1;
    auto& lamp = editor.scene().createEntity("Lamp");
    lamp.transform().position = {-1, -1, 0};
    lamp.add<vke::LightComponent>().shadows = true;
    editor.commit();
    editor.save();
    editor.selection().set(lamp.id());
    editor.frames(40);
    editor.openScene("scenes/main.scene");
    const auto* loaded = &editor.entity("Hedge").get<vke::TilemapComponent>()->legend.at("#");
    check(loaded->texture && loaded->frame == 1 && editor.usersOf("assets/many/0.tga").size() == 1, "Tile pictures are loaded and tracked like others");
    editor.selection().set(editor.entity("Lamp").id());
    editor.frames(3);
    editor.shot("lamp-2d");
    editor.selection().set(editor.entity("Hedge").id());
    editor.frames(3);
    editor.shot("tiles-2d");
    editor.renameFile("assets/many/0.tga", "assets/many/hedge.tga");
    check(editor.entity("Hedge").get<vke::TilemapComponent>()->legend.at("#").texturePath == "assets/many/hedge.tga", "and follow a renamed file");
}

// ---- agent activity and live project changes ---------------------------------
void activity(const fs::path& dir) {
    namespace tasks = vke::tasks;
    using nlohmann::json;
    const auto root = EditorDriver::project(dir, "activity", "basic2d");
    const auto file = root / "scenes/main.scene";
    std::string message;
    auto read = [&](const fs::path& path) {
        std::string text;
        if (!vke::readFile(path, text)) throw std::runtime_error("Cannot read " + path.string());
        return json::parse(text);
    };
    auto write = [&](const json& scene) {
        check(vke::writeFileAtomic(file, scene.dump(), message), "Write an external edit");
    };
    auto find = [](json& scene, const std::string& name) -> json& {
        for (auto& e : scene.at("entities")) if (e.value("name", "") == name) return e;
        throw std::runtime_error("Missing scene entity " + name);
    };
    EditorDriver editor(root);
    editor.save(); // migrate the template and freeze its entity ids
    editor.click(editor.row("Player"));
    auto disk = read(file);
    const auto id = find(disk, "Player")["id"];
    const auto platform = editor.entity("Platform").uuid();
    check(tasks::status(root)["selection"][0]["id"] == id, "Selection is visible to an agent");
    editor.entity("Player").transform().position.x = 2;
    editor.commit();
    editor.frames(2);
    check(tasks::status(root)["unsaved"].get<bool>(), "The editor reports unsaved work");
    check(tasks::begin(root, "Change spinner")["ok"].get<bool>(), "Start external task");
    find(disk, "Spinner")["sprite"]["layer"] = 18;
    write(disk);
    check(tasks::end(root)["ok"].get<bool>(), "Close external task");
    editor.save(); // no time for a polling interval
    disk = read(file);
    check(find(disk, "Player")["transform"]["position"][0] == 2 &&
          find(disk, "Spinner")["sprite"]["layer"] == 18 && !editor.dirty(),
          "Ctrl+S reads a concurrent edit and preserves both changes");
    check(editor.scene().findByUuid(platform) && editor.selection().active() == editor.entity("Player").id(),
          "Live reload keeps entity identity and selection");

    // Local undo must leave the external change in place too.
    editor.undo();
    check(near(editor.entity("Player").transform().position.x, -1.6f) &&
          editor.entity("Spinner").get<vke::SpriteComponent>()->layer == 18, "Rebase local undo");
    editor.redo();
    check(!editor.dirty(), "Return to the saved version after a rebase");
    editor.entity("Player").transform().position.y = 1;
    editor.commit();
    find(disk, "Player")["transform"]["position"][0] = 3;
    write(disk);
    editor.frames(36);
    check(editor.dirty() && near(editor.entity("Player").transform().position, {3, 1, 0}),
          "Idle watcher combines different axes");
    find(disk, "Player")["transform"]["position"][1] = -2;
    write(disk);
    editor.frames(36);
    const auto status = tasks::status(root);
    check(status["conflicts"].size() == 1 && status["conflicts"][0]["id"] == id &&
          near(editor.entity("Player").transform().position.y, 1), "Keep personal edits on conflict");
    editor.save();
    check(read(file) == disk, "Saving waits for conflict review");
    editor.shot("activity-conflict");
    editor.click(editor.panel("##dock", 160, 64)); // Keep my edits
    check(tasks::status(root)["conflicts"].empty(), "Resolve a conflict from the Activity panel");
    editor.save();
    disk = read(file);
    check(find(disk, "Player")["transform"]["position"][1] == 1, "Save the chosen value");

    editor.lockSelection(true);
    check(tasks::locks(root, "scenes/main.scene") == json::array({id}), "Set a lock in the editor");
    find(disk, "Player")["sprite"]["layer"] = 47;
    write(disk);
    editor.frames(32);
    check(editor.entity("Player").get<vke::SpriteComponent>()->layer != 47 &&
          tasks::status(root)["conflicts"].size() == 1, "Flag a locked edit even on a clean scene");
    editor.click(editor.panel("##dock", 160, 64));
    editor.lockSelection(false);
    editor.save();
    check(tasks::note(root, "scenes/main.scene", id, "Make this one bigger")["ok"].get<bool>(),
          "Pin a note to an entity");
    editor.frames(32);
    editor.showActivity(true);
    editor.shot("activity-notes");
    editor.showActivity();
    editor.shot("activity-history");

    // A partial external save must never be treated as an empty replacement.
    disk = read(file);
    check(vke::writeFileAtomic(file, "{", message), "Simulate an interrupted edit");
    editor.save();
    std::string bytes;
    check(vke::readFile(file, bytes) && bytes == "{" && editor.scene().findByUuid(platform),
          "An invalid scene cannot be overwritten by a stale one");
    write(disk);
    editor.pollFiles();
    editor.play();
    check(editor.playing() && tasks::status(root)["playing"].get<bool>(), "Play is reported");
    find(disk, "Platform")["sprite"]["layer"] = 83;
    write(disk);
    editor.frames(36);
    check(editor.entity("Platform").get<vke::SpriteComponent>()->layer != 83, "Delay scene changes during Play");
    editor.stop();
    check(editor.entity("Platform").get<vke::SpriteComponent>()->layer == 83 && !editor.dirty(),
          "Apply the waiting scene at Stop");
    editor.showActivity(false);
    auto settings = read(root / "project.json");
    settings["gravity"] = {0, -34, 0};
    check(vke::writeFileAtomic(root / "project.json", settings.dump(), message), "Change project settings");
    editor.frames(34);
    check(near(editor.settings().gravity.y, -34), "Reload project settings");

    // A child worker tries every script, including unattached classes.
    const auto bad = root / "scripts/Fault.cpp";
    check(vke::writeFileAtomic(bad, R"(
#include <vke/Script.hpp>
#include <cstdlib>
class Fault : public vke::Script {
public:
    Fault() { std::abort(); }
    VKE_SCRIPT(Fault)
};
)", message), "Write a script with a failing constructor");
    editor.key(ImGuiKey_R, ImGuiMod_Ctrl);
    editor.build();
    check(editor.scripts().loaded() && !editor.scripts().findClass("Fault") &&
          editor.console().find("Fault.constructor") != std::string::npos,
          "The editor rejects a crashing library and keeps the previous one");
    fs::remove(bad);
    editor.key(ImGuiKey_R, ImGuiMod_Ctrl);
    editor.build();
    editor.selection().set(editor.entity("Player").id());
    editor.selection().add(editor.entity("Spinner").id());
    editor.frames(3);
    editor.shot("multi-inspector");
}

void liveAssets(const fs::path& dir) {
    using nlohmann::json;
    const auto project = EditorDriver::project(dir, "live-assets", "basic3d");
    std::string error;
    auto obj = [&](int width) {
        check(vke::writeFileAtomic(project / "assets/live.obj",
                                  "v 0 0 0\nv " + std::to_string(width) +
                                      " 0 0\nv 0 1 0\nf 1 2 3\n", error), "Change a model on disk");
    };
    obj(2);
    writeImage(project / "assets/live.tga", 32);
    EditorDriver editor(project);
    editor.addAsset("assets/live.obj");
    auto mesh = [&] { return editor.entity("live").get<vke::MeshRendererComponent>(); };
    mesh()->material.texturePath = "assets/live.tga";
    mesh()->material.texture = editor->renderer().loadTexture("assets/live.tga");
    editor.commit();
    editor.save();
    check(near(mesh()->mesh->boundsMax().x, 2) && mesh()->material.texture->width() == 32, "Initial assets");
    editor.entity("live").transform().position.y = 7;
    editor.commit();
    obj(5);
    writeImage(project / "assets/live.tga", 64);
    editor.frames(36);
    check(near(mesh()->mesh->boundsMax().x, 5) && mesh()->material.texture->width() == 64,
          "Live model and image replacement");
    check(editor.dirty() && near(editor.entity("live").transform().position.y, 7), "Asset reload keeps local edits");
    editor.createPrefab();
    const auto prefab = project / "prefabs/live.prefab";
    std::string bytes;
    check(vke::readFile(prefab, bytes), "Read the generated prefab");
    auto document = json::parse(bytes);
    document["entities"][0]["meshRenderer"]["material"]["uvScale"] = 9;
    check(vke::writeFileAtomic(prefab, document.dump(), error), "Update the prefab on disk");
    editor.frames(36);
    check(near(mesh()->material.uvScale, 9), "Open instances pick up external prefab edits");

    const auto source = fs::path(VKE_EDITOR_TEMPLATE_DIR).parent_path().parent_path() / "assets/shaders";
    fs::create_directories(project / "shaders");
    for (const char* name : {"basic.vert", "basic.frag"}) fs::copy_file(source / name, project / "shaders" / name);
    check(vke::readFile(project / "project.json", bytes), "Read shader settings");
    auto settings = json::parse(bytes);
    settings["shaders"] = json::array({{{"name", "live"}, {"vert", "shaders/basic.vert"}, {"frag", "shaders/basic.frag"}}});
    settings["postProcess"] = {{"vert","shaders/surface.vert"}, {"frag","shaders/surface.frag"}, {"data",true}};
    check(vke::writeFileAtomic(project / "project.json", settings.dump(), error), "Add a project shader");
    editor.frames(36);
    auto names = editor->renderer().shaderNames();
    check(std::find(names.begin(), names.end(), "live") != names.end() &&
          fs::exists(project / "shaders/basic.frag.spv"), "The live project compiles GLSL");
    check(!editor->renderer().postProcessEnabled(), "Scene preview starts off");
    editor.previewFilter(true);
    editor.shot("surface-preview");
    check(editor->renderer().postProcessEnabled() && editor->renderer().postProcessTime > 0, "Preview the loaded filter");
    editor.play();
    editor.stop();
    check(editor->renderer().postProcessEnabled(), "Stop restores preview");
    editor.previewFilter(false);
    editor.play();
    check(editor->renderer().postProcessEnabled(), "Play always uses the filter");
    editor.stop();
    check(!editor->renderer().postProcessEnabled(), "Preview stays off after Stop");
    check(vke::writeFileAtomic(project / "shaders/basic.frag", "#error broken\n", error), "Introduce a shader error");
    editor.frames(36);
    names = editor->renderer().shaderNames();
    check(std::find(names.begin(), names.end(), "live") != names.end() &&
          editor.console().find("Shader compilation failed") != std::string::npos, "Keep the last working shader");
}

// ---- milestone 4: gameplay -----------------------------------------------------------
struct Run {
    int coins = 0;      // still there at the end
    float seconds = 0;  // until the last one was found
    vec3 player{0};
};

// Plays the pickup template with `input`, which sees the game and the time.
template <typename Player>
Run playPickup(EditorDriver& editor, float fps, float seconds, Player&& input) {
    std::string down;
    editor->input().source = [&](const std::string& name) {
        return down.find("<" + name + ">") != std::string::npos ? 1.f : 0.f;
    };
    editor.play();
    Run run;
    auto coins = [&] {
        int count = 0;
        for (const auto& e : editor.scene().entities()) count += e->name == "Coin";
        return count;
    };
    // Entering Play took a few frames of its own.
    const int before = editor.steps();
    int frame = 0;
    for (; frame < seconds * fps && coins(); ++frame) {
        down = input(editor.scene(), frame / fps);
        editor.frames(1, 1 / fps);
    }
    run.coins = coins();
    run.seconds = frame / fps;
    run.player = editor.entity("Player").transform().position;
    check(std::abs((editor.steps() - before) / 60.f - run.seconds) < .05f, "Fixed steps keep up with time");
    if (!run.coins) editor.shot("pickup-won");
    editor.stop();
    editor->input().source = nullptr;
    return run;
}

void gameplay(const fs::path& dir) {
    EditorDriver editor(EditorDriver::project(dir, "pickup", "pickup"));
    check(editor.console().find("failed") == std::string::npos, "The template loads");
    const std::string saved = editor.serializer().serialize();
    editor.click(editor.row("Player"));
    editor.shot("pickup");

    // The same key presses give the same game at any frame rate.
    auto script = [](vke::Scene&, float t) -> std::string {
        std::string keys;
        if (t < 3.5f) keys += "<D>";
        if ((t > .3f && t < .5f) || (t > 1.4f && t < 1.6f) || (t > 2.5f && t < 2.7f)) keys += "<Space>";
        if (t >= 3.5f && t < 5) keys += "<A>";
        return keys;
    };
    Run runs[3];
    const float rates[] = {30, 60, 144};
    for (int i = 0; i < 3; ++i) runs[i] = playPickup(editor, rates[i], 6, script);
    for (const Run& run : runs)
        check(run.coins == runs[1].coins && near(run.player, runs[1].player, .2f), "Same input, same result at 30, 60 and 144 fps");
    check(runs[1].coins < 6 && runs[1].coins > 0, "Some coins were collected on the way");
    const Run again = playPickup(editor, 60, 6, script);
    check(again.player == runs[1].player && again.coins == runs[1].coins, "Repeating it is exact");

    // Plays like a person who knows the way: over the platforms from left to
    // right, then up with the lift.
    auto bot = [](vke::Scene& scene, float) -> std::string {
        const auto& player = *scene.findByName("Player");
        const vec3 p = player.transform().position, lift = scene.findByName("Lift")->transform().position;
        const bool grounded = player.get<vke::RigidBodyComponent>()->grounded;
        struct Goal {
            vec2 coin;
            float takeOff; // where to jump from
        };
        for (const Goal& goal : {Goal{{-2, -2.4f}, 0}, {{-4.5f, -.5f}, -2.2f}, {{-.5f, 1.1f}, -3.4f},
                                 {{3.2f, -.5f}, 0}, {{5, -2.4f}, 0}, {{7, 2.4f}, 5.1f}}) {
            bool left = false;
            for (const auto& e : scene.entities())
                left |= e->name == "Coin" && glm::length(vec2(e->transform().position) - goal.coin) < .1f;
            if (!left) continue;
            auto walk = [&](float x) -> std::string { return x > p.x + .1f ? "<D>" : x < p.x - .1f ? "<A>" : ""; };
            const bool riding = goal.coin.x == 7 && p.y > lift.y;
            if (!grounded || riding || goal.coin.y < p.y + .6f) return walk(goal.coin.x);
            if (std::abs(p.x - goal.takeOff) > .15f) return walk(goal.takeOff);
            if (goal.coin.x == 7 && lift.y > -1.5f) return ""; // wait for the lift
            return walk(goal.coin.x) + "<Space>";
        }
        return "";
    };
    for (const float fps : rates) {
        const Run run = playPickup(editor, fps, 30, bot);
        check(run.coins == 0, "The game can be won");
        std::cout << fps << " fps: " << run.coins << " coins left after " << run.seconds << " s\n";
    }
    check(!editor.playing() && editor.serializer().serialize() == saved && !editor.dirty(), "Playing changes nothing");
}

void scripting(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "hooks", "empty");
    std::string error;
    vke::writeFileAtomic(project / "scripts/Probe.cpp", R"(
#include <vke/Script.hpp>
class Probe : public vke::Script {
public:
    std::string log;
    int fixed = 0, frames = 0;
    vke::EntityRef other;
    void onStart() override { log += "S"; }
    void onFixedUpdate(float) override { if (++fixed == 1) log += "F"; }
    void onUpdate(float) override { if (++frames == 1) log += "U"; }
    void onCollisionEnter(const vke::Collision& c) override {
        log += c.normal.y > .9f ? "C" : "?";
        if (auto* e = spawn("prefabs/Bomb.prefab", {0, 5, 0})) e->name = "Spawned";
        scene().destroyEntity(c.other.id());
    }
    void onTriggerEnter(vke::Entity& e) override { log += e.name == "Gate" ? "T" : "?"; }
    void onTriggerExit(vke::Entity&) override { log += "t"; }
    VKE_SCRIPT(Probe, VKE_PROPERTY(log), VKE_PROPERTY(fixed), VKE_PROPERTY(frames), VKE_PROPERTY(other))
};)", error);
    fs::create_directories(project / "prefabs");
    vke::writeFileAtomic(project / "prefabs/Bomb.prefab",
                         R"({"version": 2, "entities": [{"id": "0000000000000001", "name": "Bomb", "scripts": [{"type": "Probe", "props": {}}]}]})", error);
    EditorDriver editor(project);
    auto& scene = editor.scene();
    auto& body = scene.createEntity("Body");
    body.transform().position = {0, 3, 0};
    body.add<vke::RigidBodyComponent>();
    body.add<vke::ScriptComponent>().slots.emplace_back().type = "Probe";
    auto& part = scene.createEntity("Part"); // the collider sits on a child
    scene.setParent(part, &body, false);
    part.add<vke::ColliderComponent>();
    for (auto [name, y, trigger] : {std::tuple{"Gate", 1.2f, true}, {"Floor", -2.f, false}}) {
        auto& e = scene.createEntity(name);
        e.transform().position.y = y;
        e.add<vke::ColliderComponent>().trigger = trigger;
        e.transform().scale = {4, .2f, 4};
    }
    body.add<vke::AudioSourceComponent>().clip = "assets/none.wav";
    editor.commit();
    editor.play();
    editor.frames(120);
    auto props = [&](const char* name) {
        std::map<std::string, vke::PropValue> out;
        auto& slot = editor.entity(name).get<vke::ScriptComponent>()->slots[0];
        editor.scripts().captureProps(slot);
        for (const auto& [key, value] : slot.props) out[key] = value;
        return out;
    };
    check(std::get<std::string>(props("Body")["log"]) == "SFUTtC", "Hooks run in order, also for colliders on children");
    check(!scene.findByName("Floor"), "A callback can destroy the other entity");
    // Spawned after this frame's fixed steps, so it is drawn before its first.
    check(std::get<std::string>(props("Spawned")["log"]) == "SUF", "Spawned prefabs come alive");
    editor.stop();
    check(scene.findByName("Floor") && !scene.findByName("Spawned"), "Stop undoes all of it");

    // Settings outside the scene return as well.
    auto& renderer = editor->renderer();
    const auto ambient = renderer.ambientLight;
    const auto clear = renderer.clearColor;
    editor.play();
    renderer.ambientLight = {1, 0, 0};
    renderer.clearColor = {0, 1, 0, 1};
    editor->network().onMessage = [](uint8_t, uint8_t, const std::string&) {};
    editor->close(); // what a Quit button in the game calls
    editor.frames(2);
    check(!editor.playing(), "Quitting the game stops Play and leaves the editor open");
    editor.play();
    renderer.ambientLight = {1, 0, 0};
    editor.stop();
    check(renderer.ambientLight == ambient && renderer.clearColor == clear && !editor->network().onMessage,
          "Stop restores light and background, and forgets callbacks of scripts");
}

// ---- milestone 5: the loop from edit to release ------------------------------------------
void scripts(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "loop", "basic2d");
    std::string error, original;
    const auto file = project / "scripts/Spinner.cpp";
    vke::readFile(file, original);
    EditorDriver editor(project);
    check(!editor.dirty() && editor.console().find("Scripts loaded (2 classes") != std::string::npos, "Compile on opening");
    auto speed = [&] {
        auto& slot = editor.entity("Spinner").get<vke::ScriptComponent>()->slots.at(0);
        editor.scripts().captureProps(slot);
        for (const auto& [name, value] : slot.props)
            if (name == "speed") return std::get<float>(value);
        return -1.f;
    };
    auto turn = [&](int frames) { // degrees in Play
        editor.play();
        editor.build();
        const float from = editor.entity("Spinner").transform().rotation.z;
        editor.frames(frames);
        const float degrees = editor.entity("Spinner").transform().rotation.z - from;
        editor.stop();
        return degrees;
    };
    check(near(turn(60), 90, 2), "Play runs the script");

    // Saving a broken script reports the line and keeps the last version.
    std::string broken = original;
    broken.insert(broken.find("transform()"), "wobble(); ");
    vke::writeFileAtomic(file, broken, error);
    editor.frames(40);
    check(editor.building(), "Saving a script starts a build by itself");
    editor.frames(5);
    check(editor.scripts().loaded(), "The old scripts stay available meanwhile");
    editor.build();
    const int line = 1 + int(std::count(broken.begin(), broken.begin() + broken.find("wobble"), '\n'));
    const std::string where = "scripts/Spinner.cpp:" + std::to_string(line) + ": error:";
    check(editor.console().find(where) != std::string::npos, "Name the file and line");
    check(editor.errorMessage().find("1 error") != std::string::npos, "Count the errors");
    fs::path opened;
    int openedLine = 0;
    editor.onOpenFile([&](const fs::path& path, int at) { opened = path, openedLine = at; });
    editor.click(editor.consoleLine(where));
    editor.shot("compile-error");
    check(opened == file && openedLine == line, "Clicking an error opens it");
    check(near(speed(), 90, 0) && near(turn(60), 90, 2), "The last working version still plays");

    // Fix it and press Play right away: the new version has to run.
    std::string faster = original;
    faster.replace(faster.find("speed * dt"), 10, "speed * 2 * dt");
    vke::writeFileAtomic(file, faster, error);
    editor.play();
    check(!editor.playing(), "Play waits for the new version");
    editor.build();
    check(editor.playing() && editor.errorMessage().empty(), "and then starts by itself");
    editor.stop();
    check(near(turn(60), 180, 4), "with the new behavior");

    // Property values survive, new ones get their default.
    editor.entity("Spinner").get<vke::ScriptComponent>();
    std::string more = original;
    more.replace(more.find("float speed = 90.0f;"), 20, "float speed = 10.0f; float extra = 3.0f;");
    more.replace(more.find("VKE_PROPERTY(speed)"), 19, "VKE_PROPERTY(speed), VKE_PROPERTY(extra)");
    vke::writeFileAtomic(file, more, error);
    editor.frames(40);
    editor.build();
    check(near(speed(), 90, 0), "Reloading keeps property values");
    check(editor.serializer().serialize().find("\"speed\": 90") != std::string::npos, "in the scene as well");

    // Only what changed is compiled again.
    const auto objects = project / ".vke/obj";
    const auto other = fs::last_write_time(objects / "PlayerController.cpp.o"), mine = fs::last_write_time(objects / "Spinner.cpp.o");
    vke::writeFileAtomic(project / "scripts/shared.hpp", "inline float half() { return .5f; }\n", error);
    vke::writeFileAtomic(file, "#include \"shared.hpp\"\n" + more, error);
    editor.frames(40);
    editor.build();
    const auto rebuilt = fs::last_write_time(objects / "Spinner.cpp.o");
    check(rebuilt != mine && fs::last_write_time(objects / "PlayerController.cpp.o") == other, "Compile only changed files");
    vke::writeFileAtomic(project / "scripts/shared.hpp", "inline float half() { return .25f; }\n", error);
    editor.frames(40);
    editor.build();
    check(fs::last_write_time(objects / "Spinner.cpp.o") != rebuilt, "and the ones that include a changed header");

    // Pause and single steps.
    editor.play();
    editor.frames(10);
    auto angle = [&] { return editor.entity("Spinner").transform().rotation.z; };
    editor.key(ImGuiKey_F6);
    const float held = angle();
    const int steps = editor.steps();
    editor.frames(20);
    check(editor.paused() && angle() == held && editor.steps() == steps, "Pause");
    editor.shot("paused");
    editor.key(ImGuiKey_F7);
    editor.frames(5);
    check(editor.steps() == steps + 1 && near(angle(), held + 1.5f, .01f), "Advance exactly one step");
    editor.key(ImGuiKey_F6);
    editor.frames(10);
    check(!editor.paused() && angle() > held + 10, "Continue");
    editor.key(ImGuiKey_F6);
    editor.stop();
    check(!editor.paused() && near(angle(), 35, 0), "Stopping while paused restores the scene");
    editor.play();
    editor.frames(10);
    check(angle() > 40, "The next Play is not paused");
    editor.stop();

    fs::remove(file);
    fs::remove(project / "scripts/PlayerController.cpp");
    editor.frames(40);
    editor.build();
    check(!editor.scripts().loaded(), "Deleting every script unloads them");
    check(editor.serializer().serialize().find("\"speed\": 90") != std::string::npos, "but keeps their data");
    vke::writeFileAtomic(file, original, error);
    editor.frames(40);
    editor.build();
    check(near(speed(), 90, 0), "Bringing one back restores it");
}

void package(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "My Game's", "pickup");
    fs::create_directories(project / "build/My Game's");
    std::string error, text;
    vke::writeFileAtomic(project / "build/My Game's/notes.txt", "mine", error);
    EditorDriver editor(project);
    editor.package();
    check(editor.errorMessage().find("not a packaged game") != std::string::npos && fs::exists(project / "build/My Game's/notes.txt"),
          "Never replace a folder that is something else");
    fs::remove_all(project / "build/My Game's");

    editor.entity("Player").name = "Player"; // an unsaved change is saved first
    editor.entity("Lift").transform().position.x = 6.5f;
    editor.commit();
    editor.package();
    editor.shot("package");
    const fs::path game = project / "build/My Game's";
    check(!editor.dirty() && fs::exists(game / "game/scenes/main.scene") && fs::exists(game / "game/prefabs/Coin.prefab") &&
              fs::exists(game / "game/assets/coin.wav") && fs::exists(game / "game/scripts.so"),
          "Package a game");
    check(fs::exists(project / "build/My Game's-linux.tar.gz"), "and an archive of it");
    for (const auto& entry : fs::recursive_directory_iterator(game))
        check(entry.path().extension() != ".cpp" && !entry.path().filename().string().starts_with('.'), "Leave out sources");
    editor.package();
    check(!fs::exists(game / "game/build"), "Packaging again does not include the last package");
    check(vke::listAssets(project, vke::AssetKind::Prefab) == std::vector<std::string>{"prefabs/Coin.prefab"},
          "Files inside a package are not offered as assets");
    editor.renameFile("assets/coin.wav", "assets/ding.wav");
    vke::readFile(game / "game/prefabs/Coin.prefab", text);
    check(text.find("assets/coin.tga") != std::string::npos, "or changed by a rename");
    editor.renameFile("assets/ding.wav", "assets/coin.wav");

    // Run it from somewhere else, with the project out of reach.
    const fs::path moved = dir / "elsewhere";
    fs::rename(game, moved);
    fs::rename(project, dir / "hidden");
    const auto shot = dir / "game.ppm";
    const std::string command = "cd / && VKE_SCREENSHOT='" + shot.string() + "' VKE_SCREENSHOT_FRAME=60 timeout 5 \"" +
                                (moved / "My Game's").string() + "\" > '" + (dir / "game.log").string() + "' 2>&1";
    const int status = std::system(command.c_str());
    check(WEXITSTATUS(status) == 124, "The game keeps running on its own"); // stopped by timeout
    vke::readFile(dir / "game.log", text);
    check(text.find("[vulkan]") == std::string::npos && text.find("Cannot") == std::string::npos, "without complaints");
    check(vke::readFile(shot, text) && text.starts_with("P6") && text.size() > 1280 * 720 * 3, "and draws its window");
    if (const char* folder = std::getenv("VKE_TEST_SHOTS")) fs::copy_file(shot, fs::path(folder) / "packaged.ppm", fs::copy_options::overwrite_existing);
    fs::rename(dir / "hidden", project);

    vke::writeFileAtomic(project / "scripts/Coin.cpp", "#error no", error);
    editor.package();
    check(editor.errorMessage().find("do not compile") != std::string::npos &&
              editor.console().find("scripts/Coin.cpp:1: error:") != std::string::npos,
          "Explain why a game cannot be packaged");
}

// ---- characters and models in 3D ----------------------------------------------------------
void characters(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "walkers", "firstperson");
    fs::create_directories(project / "assets");
    fs::copy_file(VKE_TEST_MODEL, project / "assets/Knight.glb");
    EditorDriver editor(project);
    auto& scene = editor.scene();
    editor.selection().set(editor.entity("Player").id());
    editor.frames(3);
    editor.key(ImGuiKey_F);
    editor.frames(3);
    editor.shot("character");

    auto& knight = scene.createEntity("Knight");
    knight.transform().position = {4, 0, 4};
    auto& look = knight.add<vke::SkinnedMeshRendererComponent>();
    look.modelPath = "assets/Knight.glb";
    look.states["idle"].clip = "Idle";
    look.states["walk"] = {"Walking_A", 1, .3f, true, ""};
    look.state = "walk";
    auto& statue = scene.createEntity("Statue");
    statue.transform().position = {7, 0, 4};
    statue.add<vke::MeshRendererComponent>().meshSource = "model:assets/Knight.glb";
    statue.add<vke::ColliderComponent>().shape = vke::ColliderComponent::Shape::Mesh;
    editor.commit();
    editor.save();
    editor.frames(40); // the watcher sees the file, models load with the scene
    editor.play();
    editor.frames(30);
    editor.stop();
    const auto* loaded = editor.entity("Knight").get<vke::SkinnedMeshRendererComponent>();
    check(loaded && loaded->model && loaded->states.size() == 2 && loaded->state == "walk", "States survive saving and Play");
    for (const char* name : {"Knight", "Statue"}) {
        editor.selection().set(editor.entity(name).id());
        editor.frames(3);
        editor.key(ImGuiKey_F);
        editor.frames(3);
        editor.shot(std::string("model-") + name);
    }
    check(!editor.dirty(), "Looking at things changes nothing");
}

// ---- portals ------------------------------------------------------------------------------
void portals(const fs::path& dir) {
    EditorDriver editor(EditorDriver::project(dir, "aperture", "portal"));
    check(editor.console().find("failed") == std::string::npos && editor.console().find("Missing") == std::string::npos,
          "The template loads");
    editor.click(editor.row("Player"));
    editor.shot("portal-editor");
    const std::string saved = editor.serializer().serialize();
    std::string down;
    editor->input().source = [&](const std::string& name) { return down.find("<" + name + ">") != std::string::npos ? 1.f : 0.f; };
    editor.play();

    auto eye = [&] { return editor.entity("Player").worldPosition(); };
    auto velocity = [&] { return editor.entity("Player").get<vke::RigidBodyComponent>()->velocity; };
    auto open = [&](const char* name) { return editor.entity(name).get<vke::PortalComponent>()->open; };
    auto look = [&](vec3 at) {
        const vec3 d = glm::normalize(at - eye());
        editor.entity("Camera").transform().rotation = glm::degrees(vec3(std::asin(d.y), std::atan2(-d.x, -d.z), 0));
    };
    auto press = [&](const char* key, int frames = 2) {
        down = key;
        editor.frames(frames);
        down.clear();
        editor.frames(2);
    };
    auto shoot = [&](const char* button, vec3 at) {
        look(at);
        press(button);
        editor.frames(40);
    };
    auto walk = [&](vec3 to, float seconds = 4) {
        for (int i = 0; i < seconds * 60; ++i) {
            vec3 d = to - eye();
            d.y = 0;
            if (glm::length(d) < .15f) break;
            look(eye() + d);
            down = "<W>";
            editor.frames(1);
        }
        down.clear();
        editor.frames(8);
    };
    auto until = [&](auto&& done, float seconds) {
        for (int i = 0; i < seconds * 60 && !done(); ++i) editor.frames(1);
        return done();
    };
    editor.frames(30);
    check(near(eye(), {0, 1.6f, -2}, .02f), "Stand on the floor");

    // Portals only stick to white walls, and stay in one piece at the edges.
    shoot("<MouseLeft>", {-6.5f, 2, -10});
    check(open("Blue Portal") == 0, "Dark walls take no portal");
    shoot("<MouseLeft>", {-5.9f, .1f, 0});
    check(open("Blue Portal") == 1 && near(editor.entity("Blue Portal").worldPosition(), {-5.3f, 1.15f, -.01f}, .02f),
          "A portal slides away from the corner and down to the floor");

    // Two portals that face each other: a tunnel without an end.
    shoot("<MouseRight>", {-3, 1.5f, -20});
    shoot("<MouseLeft>", {-3, 1.5f, 0});
    look({-3, 1.4f, 0});
    walk({-3, 0, -3});
    look({-3.2f, 1.4f, 0});
    editor.frames(5);
    editor.shot("portal-tunnel");

    // Pick up the cube and carry it through to the button.
    walk({2.3f, 0, -2.6f});
    look(editor.entity("Cube").worldPosition());
    press("<E>");
    look({2, 1.5f, -20});
    editor.frames(20);
    check(editor.entity("Cube").worldPosition().y > .9f, "Pick up the cube");
    editor.shot("portal-cube");
    walk({-3, 0, -2.2f});
    int trips = 0;
    look({-3, 1.4f, 0});
    down = "<W>";
    bool shown = false;
    for (int i = 0; i < 90 && eye().z > -10; ++i) {
        const bool before = eye().z > -10;
        editor.frames(1);
        if (!shown && editor.entity("Cube").worldPosition().z < -10) {
            shown = true;
            const auto keys = std::exchange(down, "");
            editor.shot("portal-halfway"); // the cube is through, the player is not
            down = keys;
        }
        trips += before && eye().z < -10;
    }
    down.clear();
    check(trips == 1 && eye().z < -18 && near(eye().y, 1.6f, .05f), "Walk through a portal");
    check(near(editor.entity("Camera").transform().rotation, {0, -180, 0}, 200) &&
              editor.entity("Camera").transform().forward().z > .95f,
          "and look into the room behind it");
    editor.frames(20);
    check(glm::length(editor.entity("Cube").worldPosition() - eye()) < 2.4f, "The cube came along");
    check(editor.entity("Door").worldPosition().y < 1.6f, "The door is closed");
    walk({1.7f, 0, -16.5f});
    look({3.6f, .9f, -16.5f});
    editor.frames(30);
    press("<E>");
    check(until([&] { return editor.entity("Door").worldPosition().y > 4.4f; }, 3), "The cube opens the door");
    editor.shot("portal-door");
    walk({0, 0, -19});
    walk({0, 0, -26.5f}, 5);
    check(eye().z < -26, "Go on to the second chamber");

    // Falling into the goo leads back to the checkpoint.
    walk({0, 0, -28.4f});
    look({0, 1.5f, -60});
    down = "<W><Space>"; // far enough to miss the white floor
    until([&] { return eye().y < -8; }, 4);
    check(eye().y < -8, "Fall down");
    check(until([&] { return eye().y > 1; }, 3), "The goo leads back to the ledge");
    down.clear();
    walk({0, 0, -28});
    press("<R>");
    check(near(eye(), {0, 1.65f, -26.5f}, .2f), "Return to the checkpoint");
    editor.frames(30);

    // Momentum: into the floor far below, out of the wall high above.
    walk({0, 0, -28.6f});
    shoot("<MouseLeft>", {0, -12, -34});
    check(near(editor.entity("Blue Portal").worldPosition().y, -11.99f, .01f), "A portal on the floor");
    shoot("<MouseRight>", {0, 7.2f, -25});
    check(near(editor.entity("Orange Portal").worldPosition().y, 7.2f, .4f), "A portal high on the wall");
    look({0, -12, -34});
    editor.frames(5);
    editor.shot("portal-fling");
    down = "<W>";
    until([&] { return eye().y < 0; }, 2);
    down.clear();
    // Steer over the portal while falling.
    until([&] {
        const vec3 off = editor.entity("Blue Portal").worldPosition() - eye();
        const float yaw = glm::radians(editor.entity("Camera").transform().rotation.y);
        const vec3 forward(-std::sin(yaw), 0, -std::cos(yaw));
        const float wanted = glm::dot(vec3(off.x, 0, off.z), forward) * 3 - glm::dot(velocity(), forward);
        down = wanted > .2f ? "<W>" : wanted < -.2f ? "<S>" : "";
        return eye().y > 3;
    }, 3);
    down.clear();
    check(eye().y > 3 && velocity().z < -17, "Come out of the wall as fast as you fell");
    editor.frames(12);
    editor.shot("portal-flying");
    until([&] { return editor.entity("Player").get<vke::RigidBodyComponent>()->grounded; }, 3);
    editor.frames(3);
    check(eye().z < -39 && near(eye().y, .6f, .02f), "Land on the far ledge");
    look({0, .2f, -47});
    editor.frames(60);
    editor.shot("portal-cake");
    editor.stop();
    editor->input().source = nullptr;
    check(editor.serializer().serialize() == saved && !editor.dirty(), "Stop restores the chambers");
}
} // namespace

int main(int argc, char** argv) {
    ::setenv("VKE_HEADLESS", "1", 1);
    char pattern[] = "/tmp/vke-editor-test-XXXXXX";
    const fs::path dir = ::mkdtemp(pattern);
    ::setenv("XDG_CONFIG_HOME", dir.c_str(), 1); // leave the user's recent projects alone

    try { // only a missing driver is a reason to skip
        vke::Window window(64, 64, "probe");
        vke::VulkanContext context(window);
    } catch (const std::exception& ex) {
        std::cerr << "Skipped, no headless Vulkan: " << ex.what() << '\n';
        return 77;
    }
    const std::string suite = argc > 1 ? argv[1] : "all";
    try {
        for (auto [name, run] : {std::pair{"transform", transform}, {"transform", transform3D},
                                 {"recovery", recoverySuite}, {"hierarchy", hierarchy}, {"prefab", prefab},
                                 {"assets", assets}, {"assets", assets2D},
                                 {"gameplay", gameplay}, {"gameplay", scripting},
                                 {"scripts", scripts}, {"package", package},
                                 {"activity", activity}, {"activity", liveAssets}, {"portals", portals},
                                 {"characters", characters}})
            if (suite == "all" || suite == name) run(dir);
    } catch (const std::exception& ex) {
        std::cerr << "FAILED: " << ex.what() << '\n';
        ++failures;
    }
    fs::remove_all(dir);
    return failures ? 1 : 0;
}
