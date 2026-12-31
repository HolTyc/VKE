// Scene identity, hierarchy, copies, prefabs and safe saving. No window or GPU.

#include "Check.hpp"

#include <vke/Assets.hpp>
#include <vke/File.hpp>
#include <vke/Scene.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/Script.hpp>

#include <csignal>
#include <filesystem>
#include <set>
#include <sys/resource.h>
#include <sys/stat.h>

namespace fs = std::filesystem;
using namespace vke;

namespace {
bool closeTo(const glm::mat4& a, const glm::mat4& b, float tolerance = 1e-3f) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            if (std::abs(a[c][r] - b[c][r]) > tolerance) return false;
    return true;
}

EntityRef targetOf(const Entity& e) {
    return std::get<EntityRef>(e.get<ScriptComponent>()->slots.at(0).props.at(0).second);
}

void pointAt(Entity& e, const Entity& target) {
    auto* sc = e.get<ScriptComponent>();
    if (!sc) sc = &e.add<ScriptComponent>();
    sc->slots.clear();
    sc->slots.push_back({.type = "Follow", .props = {{"target", EntityRef(target)}}, .instance = {}});
}

void transforms() {
    // Every angle combination has to survive a matrix, gimbal lock included.
    for (float x : {-90.f, -35.f, 0.f, 90.f})
        for (float y : {-170.f, 0.f, 95.f})
            for (float z : {-60.f, 0.f, 135.f})
                for (float sx : {-2.f, .5f}) {
                    Transform t;
                    t.position = {1, -2, 3};
                    t.rotation = {x, y, z};
                    t.scale = {sx, 1.5f, 3};
                    const Transform back = Transform::fromMatrix(t.matrix(), t);
                    check(closeTo(back.matrix(), t.matrix()), "Matrix round trip");
                    check(glm::length(back.rotation - t.rotation) < .1f || std::abs(x) == 90.f,
                          "Angles stay near the original");
                }
    Transform wound;
    wound.rotation = {0, 725, 0};
    check(std::abs(Transform::fromMatrix(wound.matrix(), wound).rotation.y - 725) < .1f,
          "Keep full turns");
}

void hierarchy() {
    Scene scene;
    Entity& a = scene.createEntity("A");
    Entity& b = scene.createEntity("B");
    Entity& c = scene.createEntity("C");
    a.transform().position = {3, 1, -2};
    a.transform().rotation = {20, 40, 10};
    a.transform().scale = glm::vec3(2);
    b.transform().position = {-1, 5, 0};
    b.transform().rotation = {0, 90, 30};
    c.transform().position = {0, 0, 7};
    const glm::mat4 worldB = b.worldMatrix(), worldC = c.worldMatrix();
    check(scene.setParent(b, &a) && scene.setParent(c, &b), "Reparent");
    check(closeTo(b.worldMatrix(), worldB) && closeTo(c.worldMatrix(), worldC),
          "Reparenting preserves the world pose");
    check(!scene.setParent(a, &c) && !scene.setParent(a, &a), "Reject cycles");
    check(!a.parent() && closeTo(b.worldMatrix(), worldB), "A rejected parent changes nothing");
    a.transform().position.x += 10;
    check(std::abs(c.worldPosition().x - (worldC[3].x + 10)) < 1e-3f, "Children follow");
    check(scene.setParent(c, nullptr) && closeTo(c.worldMatrix(), glm::translate(glm::mat4(1), {10, 0, 0}) * worldC),
          "Unparent in place");

    scene.setParent(c, &b);
    const uint32_t idB = b.id(), idC = c.id();
    scene.destroyEntity(a.id());
    check(!scene.find(idB) && !scene.find(idC) && scene.entities().empty(), "Destroy the whole subtree");

    // 2D parents rotate and mirror sprites without touching the unused axes.
    Scene flat;
    flat.is2D = true;
    Entity& p = flat.createEntity("P");
    Entity& s = flat.createEntity("S");
    p.transform().rotation.z = 90;
    p.transform().scale = {-2, 2, 1};
    s.transform().position = {4, 0, 9};
    const glm::mat4 before = s.worldMatrix(true);
    flat.setParent(s, &p);
    check(closeTo(s.worldMatrix(true), before) && s.transform().position.z == 9, "2D reparent");
}

void iteration() {
    Scene scene;
    for (int i = 0; i < 4; ++i) scene.createEntity("Old").add<LightComponent>();
    int visited = 0;
    scene.forEach<LightComponent>([&](Entity& e, LightComponent&) {
        ++visited;
        if (e.name != "Old") return;
        for (int i = 0; i < 20; ++i) scene.createEntity("New").add<LightComponent>();
        const uint32_t id = e.id();
        scene.destroyEntity(id);
        check(!scene.find(id), "Destroyed entities disappear at once");
        check(e.name == "Old", "but stay alive until the loop ends");
    });
    check(visited == 84 && scene.entities().size() == 80, "Create and destroy while iterating");
}

void migration() {
    const std::string old = R"({"version":1,"entities":[
        {"name":"Cube","transform":{"position":[0.1,2,0]},"meshRenderer":{"mesh":"primitive:cube"}},
        {"name":"Cube","sprite":{"color":[0.08,0.85,0.65,1.0],"layer":2,"texture":"gone.png"}}]})";
    Scene a, b;
    std::string error;
    check(SceneSerializer(a, fs::path{}).deserialize(old, error), "Load version 1");
    check(SceneSerializer(b, fs::path{}).deserialize(old, error), "Load version 1 again");
    check(a.entities().size() == 2 && a.entities()[0]->uuid() == b.entities()[0]->uuid(),
          "Migrated ids are stable");
    check(a.entities()[0]->uuid() != a.entities()[1]->uuid(), "Same names get different ids");
    const std::string saved = SceneSerializer(a, fs::path{}).serialize();
    check(saved.find("\"version\": 2") != std::string::npos, "Save as version 2");
    check(saved.find("0.08,") != std::string::npos, "Write short floats");
    check(saved.find("primitive:cube") != std::string::npos && saved.find("gone.png") != std::string::npos,
          "Keep references to assets that are not loaded");
    check(SceneSerializer(b, fs::path{}).deserialize(saved, error) &&
              SceneSerializer(b, fs::path{}).serialize() == saved,
          "Saving is stable");

    for (const char* bad : {"", "[]", "{}", R"({"entities":[3]})", R"({"version":99,"entities":[]})",
                            R"({"version":"x","entities":[]})"})
        check(!SceneSerializer(b, fs::path{}).deserialize(bad, error) && b.entities().size() == 2,
              "A bad file leaves the scene alone");
    // Wrong types fall back to defaults, and a cycle in the file is broken up.
    check(SceneSerializer(b, fs::path{}).deserialize(
              R"({"version":2,"entities":[
                {"id":"1","parent":"2","name":"X","transform":{"position":[null,1,2],"scale":"no"}},
                {"id":"2","parent":"1","name":5,"scripts":{}}]})", error),
          "Tolerate odd values");
    check(b.entities()[0]->transform().scale == glm::vec3(1), "Defaults for odd values");
}

void copies() {
    Scene scene;
    Entity& outside = scene.createEntity("Outside");
    Entity& root = scene.createEntity("Root");
    Entity& child = scene.createEntity("Child");
    scene.setParent(child, &root);
    scene.setParent(root, &outside);
    pointAt(root, child);
    pointAt(child, outside);

    SceneSerializer io(scene, fs::path{});
    std::string error;
    const auto top = io.paste(io.copy({root.id()}), error);
    check(top.size() == 1 && scene.entities().size() == 5, "Copy a subtree");
    Entity& copy = *scene.find(top.at(0));
    check(copy.uuid() != root.uuid() && copy.parent() == &outside, "A copy is a new sibling");
    check(targetOf(copy).get(scene) == copy.children().at(0), "Copies refer to each other");
    check(targetOf(root).get(scene) == &child, "The original keeps its reference");
    check(targetOf(*copy.children().at(0)).get(scene) == &outside, "Outside references are shared");
    std::set<uint64_t> ids;
    for (auto& e : scene.entities()) ids.insert(e->uuid());
    check(ids.size() == 5, "Ids are unique");
}

void prefabs(const fs::path& dir) {
    Scene scene;
    SceneSerializer io(scene, dir);
    std::string error;
    auto reload = [&](const std::string& json) {
        check(!json.empty() && io.deserialize(json, error), "Reload");
        check(io.serialize() == SceneSerializer(scene, dir).serialize(), "Serialize again");
    };
    Entity& enemy = scene.createEntity("Enemy");
    enemy.transform().position = {5, 0, 0};
    Entity& gun = scene.createEntity("Gun");
    gun.add<LightComponent>().intensity = 2;
    scene.setParent(gun, &enemy, false);
    pointAt(enemy, gun);
    Entity& watcher = scene.createEntity("Watcher");
    pointAt(watcher, gun);

    reload(io.createPrefab(enemy, "enemy.prefab", error));
    check(scene.entities().size() == 3, "An instance replaces the entities");
    Entity* first = scene.findByName("Enemy");
    check(first->transform().position.x == 5, "The instance keeps its place");
    check(targetOf(*scene.findByName("Watcher")).get(scene) == first->children().at(0),
          "References from outside follow the new ids");
    for (const auto& change : io.overrides(*first)) check(change.placement, "Only the place differs");

    const uint32_t secondId = io.instantiate("enemy.prefab", error);
    Entity* second = scene.find(secondId);
    check(second && second->uuid() != first->uuid(), "Instantiate");
    check(targetOf(*second).get(scene) == second->children().at(0) &&
              targetOf(*first).get(scene) == first->children().at(0),
          "Instances have independent references");

    // Overrides hold exactly the edited fields.
    second->children().at(0)->get<LightComponent>()->intensity = 9;
    second->children().at(0)->add<CameraComponent>();
    std::vector<PrefabOverride> changes = io.overrides(*second);
    check(changes.size() == 2 && changes[0].field == "/camera" && changes[1].field == "/light/intensity",
          "List explicit overrides");
    const uint64_t secondUuid = second->uuid();
    const std::string withChanges = io.serialize();
    reload(io.revert(*second, changes[1]));
    second = scene.findByUuid(secondUuid);
    check(second->children().at(0)->get<LightComponent>()->intensity == 2, "Revert a field");
    check(second->children().at(0)->has<CameraComponent>(), "Reverting leaves other overrides");

    // Editing the prefab updates what an instance has not overridden.
    reload(withChanges);
    Scene edit;
    SceneSerializer prefab(edit, dir);
    check(prefab.loadFromFile(dir / "enemy.prefab", error), "Open a prefab like a scene");
    edit.findByName("Gun")->get<LightComponent>()->intensity = 4;
    edit.findByName("Gun")->get<LightComponent>()->range = 50;
    check(prefab.saveToFile(dir / "enemy.prefab", error), "Save the prefab");
    reload(io.serialize());
    first = scene.findByName("Enemy");
    second = scene.findByUuid(secondUuid);
    check(first->children().at(0)->get<LightComponent>()->intensity == 4, "Instances follow the file");
    check(second->children().at(0)->get<LightComponent>()->intensity == 9 &&
              second->children().at(0)->get<LightComponent>()->range == 50,
          "Overrides win, other fields follow");

    // Apply writes the overrides back and leaves placement alone.
    second->transform().position = {0, 8, 0};
    reload(io.apply(*second, error));
    first = scene.findByName("Enemy");
    second = scene.findByUuid(secondUuid);
    check(first->children().at(0)->get<LightComponent>()->intensity == 9, "Applied to other instances");
    check(first->transform().position.x == 5 && second->transform().position.y == 8, "Places are kept");
    check(io.overrides(*second).size() == 1, "Nothing left to apply");

    // Duplicates of an instance stay instances.
    const auto copy = io.paste(io.copy({second->id()}), error);
    Entity* third = scene.find(copy.at(0));
    check(third->get<PrefabLink>() && targetOf(*third).get(scene) == third->children().at(0),
          "Duplicate an instance");
    // A removed child stays removed.
    scene.destroyEntity(third->children().at(0)->id());
    const uint64_t thirdUuid = third->uuid();
    reload(io.serialize());
    check(scene.findByUuid(thirdUuid)->children().empty(), "Removed children stay removed");
    changes = io.overrides(*scene.findByUuid(thirdUuid));
    check(changes.at(0).field.empty() && changes.at(0).entity == "Gun", "Removal is an override");
    reload(io.revert(*scene.findByUuid(thirdUuid), changes.at(0)));
    check(scene.findByUuid(thirdUuid)->children().size() == 1, "Restore a removed child");

    io.unpack(*scene.findByUuid(thirdUuid));
    const std::string complete = io.serialize();
    // Losing the file must not lose the scene's own data.
    fs::rename(dir / "enemy.prefab", dir / "moved.prefab");
    check(io.deserialize(complete, error) && io.warnings().size() == 2, "Report missing prefabs");
    check(scene.findByUuid(thirdUuid)->children().size() == 1, "Unpacked copies need no file");
    const std::string whileMissing = io.serialize();
    fs::rename(dir / "moved.prefab", dir / "enemy.prefab");
    reload(whileMissing);
    check(io.warnings().empty() && io.serialize() == complete, "Everything returns with the file");

    check(!io.instantiate("nothing.prefab", error), "Missing prefab");
    writeFileAtomic(dir / "two.prefab", R"({"version":2,"entities":[{"name":"A"},{"name":"B"}]})", error);
    check(!io.instantiate("two.prefab", error), "A prefab needs one root");
}

// An instance can switch on what its prefab has switched off, and the reverse.
void switches(const fs::path& dir) {
    Scene scene;
    SceneSerializer io(scene, dir);
    std::string error;
    check(writeFileAtomic(dir / "door.prefab", R"({"version":2,"entities":[
        {"id":"0000000000000001","name":"Door"},
        {"id":"0000000000000002","name":"Lock","parent":"0000000000000001"},
        {"id":"0000000000000003","name":"Smoke","parent":"0000000000000001","active":false}]})", error), "Write a prefab");
    const auto member = [&](const char* name) -> Entity& { return *scene.findByName(name); };
    check(io.instantiate("door.prefab", error) && member("Lock").active() && !member("Smoke").active(), "Switches of the prefab");
    check(io.overrides(member("Door")).empty() || io.overrides(member("Door")).at(0).placement, "Nothing is changed yet");
    member("Lock").setActive(false);
    member("Smoke").setActive(true);
    const auto text = io.serialize();
    check(text.find("\"active\": false") != text.npos && text.find("\"active\": true") != text.npos && text.find("null") == text.npos,
          "Files say on or off");
    check(io.deserialize(text, error) && !member("Lock").active() && member("Smoke").active() && io.serialize() == text,
          "An instance has switches of its own");
    std::vector<PrefabOverride> changes = io.overrides(member("Door"));
    std::erase_if(changes, [](const PrefabOverride& c) { return c.placement; });
    check(changes.size() == 2 && changes[0].field == "/active" && changes[1].entity == "Smoke", "List them");
    check(io.deserialize(io.revert(member("Door"), changes.at(1)), error) && !member("Smoke").active() && !member("Lock").active(), "Revert one");
    member("Smoke").setActive(true);
    check(io.deserialize(io.apply(member("Door"), error), error) && io.instantiate("door.prefab", error), "Apply them");
    int locks = 0, smoke = 0;
    for (const auto& e : scene.entities()) locks += e->name == "Lock" && e->active(), smoke += e->name == "Smoke" && e->active();
    check(locks == 0 && smoke == 2, "Every instance follows");
}

void nestedPrefabs(const fs::path& dir) {
    Scene scene;
    SceneSerializer io(scene, dir);
    std::string error, text;
    auto reload = [&](const std::string& json) {
        check(!json.empty() && io.deserialize(json, error) && io.warnings().empty(), "Reload nested prefabs");
        const auto saved = io.serialize();
        check(io.deserialize(saved, error) && io.serialize() == saved, "Nested prefabs are stable");
    };
    auto lamp = [&](Entity& car, size_t i) -> LightComponent& { return *car.children().at(i)->children().at(0)->get<LightComponent>(); };

    // A lamp with a bulb, twice inside a car, twice inside the scene.
    Entity& stand = scene.createEntity("Stand");
    Entity& bulb = scene.createEntity("Bulb");
    bulb.add<LightComponent>().intensity = 2;
    scene.setParent(bulb, &stand, false);
    reload(io.createPrefab(stand, "lamp.prefab", error));
    Entity& body = scene.createEntity("Car");
    scene.setParent(*scene.findByName("Stand"), &body, false);
    scene.setParent(*scene.find(io.instantiate("lamp.prefab", error)), &body, false);
    lamp(body, 1).range = 7;
    pointAt(body, *body.children().at(1)->children().at(0));
    reload(io.createPrefab(body, "car.prefab", error));
    check(readFile(dir / "car.prefab", text) && text.find("\"lamp.prefab\"") != std::string::npos &&
              text.find("Bulb") == std::string::npos, "The file keeps instances, not copies");
    const uint64_t first = scene.findByName("Car")->uuid();
    const uint64_t second = scene.find(io.instantiate("car.prefab", error))->uuid();
    auto car = [&](uint64_t id) -> Entity& { return *scene.findByUuid(id); };
    check(scene.entities().size() == 10, "Two cars with two lamps each");
    check(lamp(car(second), 0).range == 10 && lamp(car(second), 1).range == 7, "Overrides inside the prefab");
    check(targetOf(car(second)).get(scene) == car(second).children().at(1)->children().at(0), "References reach nested entities");

    // The innermost file changes every car. Overrides on each level win.
    lamp(car(first), 0).intensity = 9;
    const auto before = io.serialize();
    Scene edit;
    SceneSerializer inner(edit, dir);
    check(inner.loadFromFile(dir / "lamp.prefab", error), "Open the inner prefab");
    edit.findByName("Bulb")->get<LightComponent>()->intensity = 4;
    edit.findByName("Bulb")->get<LightComponent>()->range = 30;
    check(inner.saveToFile(dir / "lamp.prefab", error), "Save the inner prefab");
    reload(before);
    check(lamp(car(second), 0).intensity == 4 && lamp(car(second), 0).range == 30, "Inner changes arrive");
    check(lamp(car(first), 0).intensity == 9 && lamp(car(second), 1).range == 7, "Overrides win on both levels");

    // Applying keeps the nesting and reaches the other car.
    // So do entities added in the scene, plain ones and instances.
    Entity& seat = scene.createEntity("Seat");
    scene.setParent(seat, &car(first), false);
    pointAt(car(first), seat);
    scene.setParent(*scene.find(io.instantiate("lamp.prefab", error)), &seat, false);
    const auto applied = io.apply(car(first), error);
    check(readFile(dir / "car.prefab", text) && text.find("\"lamp.prefab\"") != std::string::npos &&
              text.find("Bulb") == std::string::npos && text.find("Seat") != std::string::npos,
          "Apply keeps instances inside the file");
    reload(applied);
    check(lamp(car(second), 0).intensity == 9 && lamp(car(second), 1).intensity == 4, "Applied to the other car");
    for (const uint64_t id : {first, second}) {
        const auto parts = car(id).children();
        check(parts.size() == 3 && parts.at(2)->name == "Seat" && parts.at(2)->children().size() == 1 &&
                  targetOf(car(id)).get(scene) == parts.at(2), "Added entities reach every car once");
    }
    check(readFile(dir / "lamp.prefab", text) && text.find("9.0") == std::string::npos, "The inner file is untouched");

    // Files that contain each other are reported and lose nothing.
    check(inner.loadFromFile(dir / "lamp.prefab", error) &&
              edit.setParent(*edit.find(inner.instantiate("car.prefab", error)), edit.findByName("Stand"), false) &&
              inner.saveToFile(dir / "lamp.prefab", error), "Build a cycle");
    check(io.deserialize(before, error) && !io.warnings().empty() &&
              io.warnings().at(0).find("contains itself") != std::string::npos, "Report a cycle");
    fs::remove(dir / "lamp.prefab");
    fs::remove(dir / "car.prefab");
}

void saving(const fs::path& dir) {
    const fs::path file = dir / "main.scene";
    std::string error, text;
    check(writeFileAtomic(file, "first", error), "Create a file");
    ::chmod(file.c_str(), 0640);
    check(writeFileAtomic(file, "second", error) && readFile(file, text) && text == "second", "Replace it");
    struct stat info {};
    ::stat(file.c_str(), &info);
    check((info.st_mode & 0777) == 0640, "Keep permissions");
    fs::create_symlink("main.scene", dir / "link.scene");
    check(writeFileAtomic(dir / "link.scene", "third", error) && fs::is_symlink(dir / "link.scene") &&
              readFile(file, text) && text == "third",
          "Write through links");

    // Run out of space halfway through a save.
    rlimit old{}, small{};
    ::getrlimit(RLIMIT_FSIZE, &old);
    small = old;
    small.rlim_cur = 4096;
    std::signal(SIGXFSZ, SIG_IGN);
    ::setrlimit(RLIMIT_FSIZE, &small);
    const bool wrote = writeFileAtomic(file, std::string(100'000, 'x'), error);
    ::setrlimit(RLIMIT_FSIZE, &old);
    check(!wrote && !error.empty(), "Report an interrupted save");
    check(readFile(file, text) && text == "third", "An interrupted save keeps the old file");
    int entries = 0;
    for ([[maybe_unused]] auto& e : fs::directory_iterator(dir)) ++entries;
    check(entries == 2, "No temporary files are left behind");

    check(!writeFileAtomic(dir / "missing/main.scene", "x", error), "Missing folder");
    if (::geteuid() != 0) {
        ::chmod(file.c_str(), 0440);
        check(!writeFileAtomic(file, "x", error), "Respect read-only files");
    }
}

void references(const fs::path& dir) {
    fs::create_directories(dir / "scenes");
    fs::create_directories(dir / "scripts");
    fs::create_directories(dir / ".vke");
    std::string error, text;
    const std::string scene = R"({"version": 2, "entities": [
        {"id": "0000000000000001", "name": "assets/ship.png", "sprite": {"texture": "assets/ship.png"},
         "scripts": [{"type": "Gun", "props": {"image": "assets/ship.png", "label": "see assets/ship.png"}}]},
        {"id": "0000000000000002", "name": "B", "meshRenderer": {"mesh": "model:assets/ship.png.d/a.obj",
         "material": {"texture": "assets/shipyard.png"}}},
        {"id": "0000000000000003", "prefab": "prefabs/x.prefab", "overrides":
         {"0000000000000009": {"sprite": {"texture": "assets/ship.png"}}}}]})";
    writeFileAtomic(dir / "scenes/a.scene", scene, error);
    writeFileAtomic(dir / "scenes/b.scene", "not json", error);
    writeFileAtomic(dir / ".vke/hidden.scene", scene, error);
    writeFileAtomic(dir / "scripts/gun.cpp", "load(\"assets/ship.png\");", error);
    const std::string settings = "{\n  \"name\": \"Z\",\n  \"mainScene\": \"scenes/a.scene\"\n}\n";
    writeFileAtomic(dir / "project.json", settings, error);

    std::vector<std::string> problems;
    auto changed = renameProjectReferences(dir, "assets/ship.png", "art/boat.png", problems);
    check(changed == std::vector<fs::path>{"scenes/a.scene"}, "Update only files that refer to it");
    check(problems.size() == 1 && problems[0].find("scripts/gun.cpp") == 0, "Point at scripts that mention it");
    readFile(dir / "scenes/a.scene", text);
    auto count = [&](const std::string& what) {
        int n = 0;
        for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; ++at) ++n;
        return n;
    };
    check(count("\"art/boat.png\"") == 3 && count("\"assets/ship.png\"") == 1, "Rename sprite, override and property");
    check(count("assets/shipyard.png") == 1 && count("model:assets/ship.png.d/a.obj") == 1 && count("see assets") == 1,
          "Leave similar names and text alone");
    changed = renameProjectReferences(dir, "assets", "media", problems);
    readFile(dir / "scenes/a.scene", text);
    check(count("media/shipyard.png") == 1 && count("model:media/ship.png.d/a.obj") == 1, "Rename a folder");
    changed = renameProjectReferences(dir, "scenes", "levels", problems);
    readFile(dir / "project.json", text);
    check(changed == std::vector<fs::path>{"project.json"} && text.find("levels/a.scene") != std::string::npos &&
              text.find("name") < text.find("mainScene"),
          "Update the project settings in their order");
    readFile(dir / ".vke/hidden.scene", text);
    check(text == scene, "Skip hidden folders");

    check(filesUsing(dir, "media") == std::vector<fs::path>{"scenes/a.scene"} && filesUsing(dir, "med").empty(),
          "Find users of a folder");
    const auto missing = missingAssets(dir, [](const std::string& path) { return path == "art/boat.png"; });
    check(missing.size() == 3 && missing[0].path == "media/ship.png.d/a.obj", "List missing files");
}
} // namespace

int main() {
    char pattern[] = "/tmp/vke-scene-format-XXXXXX";
    const fs::path dir = ::mkdtemp(pattern);
    fs::create_directories(dir / "saving");
    transforms();
    hierarchy();
    iteration();
    migration();
    copies();
    prefabs(dir);
    switches(dir);
    nestedPrefabs(dir);
    saving(dir / "saving");
    references(dir / "references");
    fs::remove_all(dir);
    return failures ? 1 : 0;
}
