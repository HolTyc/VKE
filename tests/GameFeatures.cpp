// The same gameplay data, painting widget and art checks used in a real
// project, without constructing a Vulkan device or loading game code.
#include "Check.hpp"

#include <vke/Art.hpp>
#include <vke/Assets.hpp>
#include <vke/File.hpp>
#include <vke/GameInspector.hpp>
#include <vke/GameUI.hpp>
#include <vke/Physics.hpp>
#include <vke/Scene.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/Session.hpp>
#include <vke/Tilemap.hpp>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>

using namespace vke;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

void session() {
    Session run;
    run.set("score", 10);
    run.set("name", "Quill");
    run.set("respawn", glm::vec3(3));
    check(run.get("score", 0) == 10 && run.get<std::string>("name") == "Quill", "Typed session values");
    check(run.get("score", .5f) == 10.f && run.get("score", false), "Numbers convert to each other");
    check(run.get<glm::vec3>("respawn") == glm::vec3(3) && run.get("respawn", 7) == 7, "Another type gives the fallback, with a warning");
    run.erase("score");
    check(!run.contains("score") && run.contains("name"), "Removing one key");
    run.clear();
    check(run.get<std::string>("name").empty(), "Empty state for a new run");
}

void spriteSheets() {
    SpriteAnimationComponent a;
    a.columns = 4;
    a.rows = 2;
    a.clips = {{"walk", {0, 4, 8, true}}, {"jump", {4, 3, 5, false}}};
    check(a.play("walk"), "Play a named clip");
    a.advance(.375f);
    check(a.frame() == 3 && a.play("walk") && a.frame() == 3, "Selecting the current clip keeps its clock");
    a.advance(.75f);
    check(a.frame() == 1, "Wrap across multiple loops");
    check(!a.play("missing") && a.clip == "walk", "An unknown clip leaves playback alone");
    a.play("jump");
    const auto uv = a.uv(128, 64);
    check(a.frame() == 4 && uv.x > 0 && uv.z < .25f && uv.y > .5f && uv.w < 1, "UVs stay inside the right frame");
    a.advance(20);
    check(a.frame() == 6 && !a.playing, "A one-shot holds its last frame");
    a.play("jump", true);
    check(a.playing && a.frame() == 4, "Explicit restart repeats a one-shot");
}

void gameUI() {
    Scene scene;
    auto& a = scene.createEntity("First").add<UIComponent>();
    auto& b = scene.createEntity("Second").add<UIComponent>();
    auto& label = scene.createEntity("A label").add<UIComponent>();
    a.kind = b.kind = "button";
    a.order = 1;
    b.anchor = {1, 0};
    b.offset = {-16, 8};
    check(b.topLeft({1280, 720}) == glm::vec2{1064, 8}, "Right edge anchor");
    const glm::vec2 size{640, 360};
    updateButtons(scene, size, {.accept = true});
    check(b.focused && b.clicked && !a.clicked && !label.clicked, "First button by explicit order");
    updateButtons(scene, size, {.previous = true});
    check(a.focused && !a.clicked && !b.clicked, "Wrap focus and clear activation");
    updateButtons(scene, size, {.click = true, .cursor = {615, 16}});
    check(b.clicked && b.hovered && b.focused, "Mouse works with scaled viewport coordinates");
    b.enabled = false;
    updateButtons(scene, size, {.click = true, .cursor = {615, 16}});
    check(!b.focused && !b.clicked && !a.clicked, "Disabled clicks do not fall through to keyboard focus");
    b.enabled = true;
    b.anchor = a.anchor;
    b.offset = a.offset;
    updateButtons(scene, size, {.click = true, .cursor = size * .5f});
    check(a.clicked && !b.clicked, "Top button wins overlaps");
    a.visible = false;
    updateButtons(scene, size, {.accept = true});
    check(!a.clicked && b.clicked, "Hidden buttons cannot be activated");

    a.visible = true;
    b.enabled = false;
    updateButtons(scene, size, {});
    check(a.focused, "Only enabled button gets focus");
    b.enabled = true;
    updateButtons(scene, size, {.accept = true});
    check(b.clicked && !a.clicked, "Newly enabled first choice replaces automatic focus before activation");
    updateButtons(scene, size, {.next = true});
    b.enabled = false;
    updateButtons(scene, size, {});
    b.enabled = true;
    updateButtons(scene, size, {});
    check(a.focused && !b.focused, "A new choice preserves player navigation");
    b.focus();
    updateButtons(scene, size, {.accept = true});
    check(b.clicked && !a.clicked, "A request selects an earlier button before activation");
    a.focus();
    updateButtons(scene, size, {});
    check(a.focused && !b.focused && !a.clicked, "Requesting focus does not activate a button");
    b.focus();
    b.visible = false;
    updateButtons(scene, size, {});
    b.visible = true;
    updateButtons(scene, size, {.accept = true});
    check(a.clicked && !b.clicked, "A hidden button discards pending focus");

    // A menu that is switched off as a whole.
    b.visible = true;
    auto& menu = scene.createEntity("Menu");
    for (const char* name : {"First", "Second"}) scene.setParent(*scene.findByName(name), &menu);
    menu.setActive(false);
    updateButtons(scene, size, {.accept = true});
    check(!a.clicked && !b.clicked && !a.focused && !b.focused, "Buttons that are switched off do not respond");
    menu.setActive(true);
    updateButtons(scene, size, {.accept = true});
    check(b.clicked && !a.clicked, "and start with the first one again");
}

void worldLabels() {
    Scene scene;
    scene.is2D = true;
    const glm::vec2 size{1280, 720};
    check(!worldToScreen(scene, {}, size), "No projection without a camera");
    auto& camera = scene.createEntity("Camera");
    auto& lens = camera.add<CameraComponent>();
    lens.orthoSize = 7.5f;
    auto& player = scene.createEntity("Player");
    player.transform().position = {2, 1, 0};
    auto& label = scene.createEntity("Name").add<UIComponent>();
    label.kind = "button";
    label.follow = player.uuid();
    player.setActive(false);
    updateButtons(scene, size, {.click = true, .cursor = {736, 272}});
    check(!label.clicked, "Nor does the label of somebody who is switched off");
    player.setActive(true);
    label.size = {80, 20};
    label.offset = {0, -40};
    const auto at = worldToScreen(scene, player.worldPosition(), size);
    check(at && glm::distance(*at, {736, 312}) < .01f, "2D projection uses 48 pixels per unit at this height");
    updateButtons(scene, size, {.click = true, .cursor = {736, 272}});
    check(label.clicked, "The label is clickable above its target");
    player.transform().position = {5, 3, 0};
    camera.transform().position = {2, 1, 0};
    updateButtons(scene, {800, 360}, {.click = true, .cursor = {472, 112}});
    check(label.clicked, "Hit testing follows a moving player, camera and resized viewport");
    auto& editor = scene.createEntity("Editor");
    editor.add<CameraComponent>().primary = false;
    editor.transform().position = player.transform().position;
    check(worldToScreen(scene, player.worldPosition(), size, editor.id()) == size * .5f,
          "A camera override centers the label in the editor");
    player.transform().position.x = 100;
    updateButtons(scene, size, {.accept = true});
    check(!label.focused && !label.clicked, "Offscreen buttons cannot take focus");
    scene.destroyEntity(player.id());
    updateButtons(scene, size, {.accept = true});
    check(!label.focused && !label.clicked, "A removed target hides its button");

    scene.is2D = false;
    lens.fov = 90;
    lens.farClip = 10;
    const auto front = worldToScreen(scene, {3, 2, -2}, size);
    check(front && glm::distance(*front, {820, 180}) < .01f, "Perspective uses vertical FOV and downward screen Y");
    check(!worldToScreen(scene, {2, 1, 2}, size) && !worldToScreen(scene, {2, 1, -.01f}, size) &&
          !worldToScreen(scene, {2, 1, -11}, size) && !worldToScreen(scene, {2, 1, -1}, {}),
          "Behind, near, far and empty viewport are clipped");
    camera.transform().rotation.y = 90;
    const auto turned = worldToScreen(scene, {0, 1, 0}, size);
    check(turned && glm::distance(*turned, size * .5f) < .01f, "Turning the camera changes the visible direction");
}

void uiStyles(const fs::path& dir) {
    Scene scene;
    SceneSerializer io(scene, dir);
    std::string error;
    if (!io.deserialize(R"({"version":2,"entities":[
        {"id":"0000000000000001","name":"Plain","ui":{"text":"Plain"}},
        {"id":"0000000000000002","name":"Button","ui":{"kind":"button"}},
        {"id":"0000000000000003","name":"Panel","ui":{"kind":"panel","background":[0,0,1,1],
            "follow":{"entity":"0000000000000001"},"offset":[0,-40]}},
        {"id":"0000000000000004","name":"Label","ui":{"text":"Snow","background":[0,0,0,1],
            "outline":[1,0,0,1],"outlineWidth":2,"shadow":[0,1,0,1],"shadowOffset":[3,4]}}
    ]})", error)) return check(false, error.c_str());
    const auto saved = io.serialize();
    check(!json::parse(saved)["entities"][0]["ui"].contains("outline"), "Plain labels omit unused styling");
    check(!json::parse(saved)["entities"][0]["ui"].contains("follow"), "Fixed widgets omit the target");
    check(io.deserialize(saved, error) && io.serialize() == saved, "UI styles round trip");
    auto ui = [&](const char* name) { return scene.findByName(name)->get<UIComponent>(); };
    check(ui("Plain")->background.a == 0 && ui("Button")->background.a == 1, "Only controls default to opaque backgrounds");
    check(ui("Label")->outlineWidth == 2 && ui("Label")->shadowOffset == glm::vec2(3, 4), "Read text effect dimensions");
    ui("Button")->visible = false;
    check(ui("Panel")->follow == 1, "Follow reference survives serialization");
    scene.is2D = true;
    scene.createEntity("Camera").add<CameraComponent>().orthoSize = 7.5f;
    scene.findByName("Plain")->transform().position = {2, 1, 0};
    auto* context = ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = {1280, 720};
    ImGui::GetIO().Fonts->Build();
    ImGui::NewFrame();
    drawGameUI(scene, {}, {1280, 720});
    const auto& vertices = ImGui::GetBackgroundDrawList()->VtxBuffer;
    auto drawn = [&](ImU32 color) {
        return std::any_of(vertices.begin(), vertices.end(), [&](const ImDrawVert& v) { return v.col == color; });
    };
    check(drawn(IM_COL32(0,0,255,255)) && drawn(IM_COL32_BLACK), "Panel and text background draw independently");
    const auto panel = std::find_if(vertices.begin(), vertices.end(), [](const ImDrawVert& v) {
        return v.col == IM_COL32(0,0,255,255);
    });
    check(panel != vertices.end() && std::abs(panel->pos.x - 636) < .01f && std::abs(panel->pos.y - 248) < .01f,
          "Draw the panel centered 40 pixels above the projected target");
    check(drawn(IM_COL32(255,0,0,255)) && drawn(IM_COL32(0,255,0,255)) && drawn(IM_COL32_WHITE),
          "Text draws the outline, shadow and foreground");
    ImGui::EndFrame();
    ImGui::DestroyContext(context);
}

void tiles() {
    Scene scene;
    scene.is2D = true;
    auto& level = scene.createEntity("Level");
    level.transform().position = {-3, 2, 0};
    auto& map = level.add<TilemapComponent>();
    map.tileSize = .5f;
    map.rows = {"...+...", "#####.#"};
    map.legend = {{"#", {glm::vec4(1), true}}, {"+", {glm::vec4(1), false}}};
    int runs = 0;
    forEachTileRun(map, [&](const Tile&, auto, auto) { ++runs; });
    check(runs == 3, "Long platforms batch into one box");
    const auto below = [&](float x) { return Physics::raycast(scene, {x, 4, 0}, {0, -1, 0}, 6); };
    auto hit = below(-1.5f);
    check(hit.entity == &level && std::abs(hit.point.y - 1.75f) < .001f, "Ray passes the decorative tile");
    check(!below(-.5f) && below(0), "Ray sees a real hole in a tile row");
    Physics physics;
    auto& runner = scene.createEntity("Runner");
    runner.transform().position = {-2, 5, 0};
    runner.add<ColliderComponent>();
    auto& body = runner.add<RigidBodyComponent>();
    body.velocity.y = -400;
    physics.step(scene, 1.f / 60);
    check(body.grounded && std::abs(runner.worldPosition().y - 2.25f) < .01f, "Swept body lands on a tile");
    check(scene.entities().size() == 2 && physics.events().size() == 1, "Contacts belong to the tilemap");
    map.rows[1] = ".....##";
    physics.step(scene, 1.f / 60);
    check(!body.grounded && !physics.events().empty() && physics.events()[0].type == ContactEvent::Type::CollisionExit,
          "Repainting changes collision immediately");
}

void paint() {
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.DisplaySize = {640, 480};
    io.IniFilename = nullptr;
    io.Fonts->Build();
    TilemapComponent map;
    map.rows = {"....", "...."};
    map.legend["#"].solid = true;
    ImVec2 corner;
    auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({410, 410});
        ImGui::Begin("Inspector");
        const bool changed = drawTilemapInspector(map);
        corner = ImGui::GetItemRectMin();
        ImGui::End();
        ImGui::Render();
        return changed;
    };
    frame();
    io.AddMousePosEvent(corner.x + 18, corner.y + 18);
    frame();
    io.AddMouseButtonEvent(0, true);
    check(frame() && map.rows[0] == "#...", "Left brush repaints one tile");
    io.AddMousePosEvent(corner.x + 96, corner.y + 18);
    check(frame() && map.rows[0] == "####", "A quick drag leaves no gaps");
    io.AddMouseButtonEvent(0, false);
    frame();
    io.AddMouseButtonEvent(1, true);
    check(frame() && map.rows[0] == "###.", "Right brush erases one tile");
    io.AddMouseButtonEvent(1, false);
    frame();

    // Choose a picture for the tile, then a frame of the sheet.
    auto& tile = map.legend["#"];
    tile.columns = 4;
    tile.rows = 2;
    ImVec2 sheet;
    TilePictures pictures;
    bool choose = true;
    pictures.choose = [&](Tile& t) {
        if (choose) t.texturePath = "assets/tiles.png";
        sheet = ImGui::GetCursorScreenPos(); // two rows further down
        sheet.y += ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing();
        return std::exchange(choose, false);
    };
    auto pick = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({410, 470});
        ImGui::Begin("Inspector");
        const bool changed = drawTilemapInspector(map, pictures);
        ImGui::End();
        ImGui::Render();
        return changed;
    };
    check(pick() && tile.texturePath == "assets/tiles.png", "Choose a sheet");
    pick();
    const float cell = (ImGui::FindWindowByName("Inspector")->ContentRegionRect.GetWidth()) / 4;
    io.AddMousePosEvent(sheet.x + cell * 2.5f, sheet.y + cell * 1.5f);
    pick();
    io.AddMouseButtonEvent(0, true);
    pick();
    io.AddMouseButtonEvent(0, false);
    check(pick() && tile.frame == 6, "Click the third frame of the second row");
    check(!pick() && map.rows[0] == "###.", "Choosing a picture leaves the map alone");
    ImGui::DestroyContext(context);
}

void roundTrip(const fs::path& dir) {
    Scene scene;
    scene.is2D = true;
    auto& player = scene.createEntity("Player");
    player.add<SpriteComponent>().texturePath = "assets/test.tga";
    auto& anim = player.add<SpriteAnimationComponent>();
    anim.columns = 2;
    anim.clips = {{"walk", {0, 2, 4, true}}};
    anim.play("walk");
    auto& camera = scene.createEntity("Camera");
    camera.add<CameraComponent>();
    camera.add<CameraFollowComponent>().target = player.uuid();
    scene.createEntity("Level").add<TilemapComponent>().rows = {"."};
    scene.createEntity("Smoke").add<ParticleEmitterComponent>().lifetime = .75f;
    scene.createEntity("Icon").add<UIComponent>().texturePath = "assets/icon.tga";
    SceneSerializer io(scene, dir);
    const auto before = io.serialize();
    std::string error;
    check(io.deserialize(before, error) && io.serialize() == before, "Game features round trip through JSON");
    check(io.saveToFile(dir / "map.scene", error), "Write an example sprite sheet reference");
    check(filesUsing(dir, "assets/icon.tga").size() == 1, "UI textures participate in asset tracking");
}

// A tiny uncompressed 4 x 2 test image, two frames.
std::string image(unsigned mask, unsigned red = 255) {
    std::string bytes(18, 0);
    bytes[2] = 2;
    bytes[12] = 4;
    bytes[14] = 2;
    bytes[16] = 32;
    bytes[17] = 40;
    for (int i = 0; i < 8; ++i) bytes.append({0, 0, char(red), char(mask & (1u << i) ? 255 : 0)});
    return bytes;
}

void art(const fs::path& dir) {
    fs::create_directories(dir / "art/source");
    fs::create_directories(dir / "assets");
    const auto asset = dir / "assets/test.tga", original = dir / "art/source/test.tga";
    std::string error;
    check(writeFileAtomic(original, image(0x55), error) &&
          writeFileAtomic(dir / "art/STYLE.md", "Palette #ff0000", error), "Original and style guide");
    check(!checkArt(dir)["ok"].get<bool>(), "Missing output is reported");
    check(writeFileAtomic(asset, image(0x55), error), "Matching artwork");
    const json matching = checkArt(dir);
    check(matching["ok"].get<bool>() && matching["pictures"][0]["grid"] == json::array({2, 1}), "Read frame grid from scene");
    check(writeFileAtomic(asset, image(0x77, 80), error), "Drifted artwork");
    const json bad = checkArt(dir);
    check(!bad["ok"].get<bool>() && bad["pictures"][0]["offPalette"] == 6 &&
          bad["pictures"][0]["movedFrames"] == json::array({0}), "Palette and per-frame drift are identified");
    check(writeFileAtomic(asset, image(0xff), error), "Opaque artwork");
    check(checkArt(dir).dump().find("art-alpha") != std::string::npos, "Lost alpha channel reported");
    std::string text;
    check(readFile(original, text) && text == image(0x55), "Art checks always leave originals untouched");
}

} // namespace

int main() {
    session();
    spriteSheets();
    gameUI();
    worldLabels();
    tiles();
    paint();
    char scratch[] = "/tmp/vke-game-features-XXXXXX";
    if (!mkdtemp(scratch)) return 1;
    uiStyles(scratch);
    roundTrip(scratch);
    art(scratch);
    fs::remove_all(scratch);
    return failures ? 1 : 0;
}
