// Validation, lossless editing and component metadata. Runs against vke-core
// without linking GLFW or the Vulkan loader.
#include "Check.hpp"

#include <vke/Assets.hpp>
#include <vke/File.hpp>
#include <vke/ProjectCheck.hpp>
#include <vke/Scene.hpp>
#include <vke/SceneEdit.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/Schema.hpp>
#include <vke/Tasks.hpp>

#include <filesystem>
#include <set>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace vke;
using nlohmann::json;

namespace {

std::string read(const fs::path& file) {
    std::string text;
    check(readFile(file, text), "Read temporary test document");
    return text;
}

void write(const fs::path& file, const json& document) {
    std::string error;
    check(writeFileAtomic(file, document.dump(), error), "Write temporary test document");
}

void templates() {
    size_t count = 0;
    for (const char* folder : {"editor/templates", "projects"}) {
        for (const auto& entry : fs::directory_iterator(fs::path(VKE_SOURCE_ROOT) / folder)) {
            const auto project = entry.path();
            if (!fs::is_regular_file(project / "project.json")) continue;
            const auto settings = json::parse(read(project / "project.json"));
            const auto errors = checkProject(project);
            if (!errors.empty()) std::cerr << project << " " << errors.dump(2) << '\n';
            check(errors.empty(), "Repository project has no structural errors");
            for (auto kind : {AssetKind::Scene, AssetKind::Prefab}) {
                for (const auto& file : listAssets(project, kind)) {
                    const auto original = read(project / file);
                    Scene scene;
                    scene.is2D = settings.value("dimension", "3D") == "2D";
                    SceneSerializer io(scene, project);
                    std::string reason;
                    check(io.deserialize(original, reason), "Load every repository scene");
                    const auto serialized = io.serialize();
                    check(io.deserialize(serialized, reason), "Reload every repository scene");
                    check(scene.entities().size() >= json::parse(original)["entities"].size(), "Keep each entity");
                    check(io.serialize() == serialized, "Normalized scene is stable");
                    check(formatScene(json::parse(original)) == formatScene(json::parse(formatScene(json::parse(original)))),
                          "Compact formatting is stable");
                    ++count;
                }
            }
        }
    }
    check(count >= 10, "Exercise every existing scene and prefab");
}

void additions(const fs::path& project) {
    fs::create_directories(project / "prefabs");
    auto prefab = json::parse(R"({"version":2,"entities":[{"name":"Object","id":"000000000000000a",
        "scripts":[{"type":"Base","props":{"speed":2}}]}]})");
    const auto file = project / "prefabs/Object.prefab";
    write(file, prefab);
    const auto level = "scenes/additions.scene";
    auto doc = json::parse(R"({"version":2,"entities":[{"id":"0000000000000001","prefab":"prefabs/Object.prefab"},
        {"id":"0000000000000002","prefab":"prefabs/Object.prefab"}]})");
    write(project / level, doc);
    auto& override = doc["entities"][0]["overrides"]["000000000000000a"];
    override = json::parse(R"({"scripts":{"1":{"type":"Local"}},"rigidBody":{"mass":2}})");
    check(checkScene(project, level, doc).empty(), "Allow an added component and the next complete script");
    override["scripts"]["3"] = {{"type","Gap"}};
    check(!checkScene(project, level, doc).empty(), "Reject script gaps");
    auto add = json::parse(R"({"entity":"0000000000000001","path":"/scripts/-","value":{"type":"Local","props":{}}})");
    check(sceneEdit(project, level, add)["ok"], "Add one local script");
    prefab["entities"][0]["scripts"][0]["props"]["speed"] = 4;
    prefab["entities"][0]["scripts"].push_back({{"type","New"}});
    write(file, prefab);
    const auto entities = sceneQuery(project, level, json::array({"0000000000000001","0000000000000002"}))["entities"];
    check(entities[0]["scripts"].size() == 3 && entities[0]["scripts"][2]["type"] == "Local" &&
          entities[0]["scripts"][0]["props"]["speed"] == 4 && entities[1]["scripts"].size() == 2,
          "Both instances inherit changes and only one keeps its addition");
}

void schema() {
    const auto& s = componentSchema();
    check(s["transform"]["fields"]["scale"]["default"] == json::array({1,1,1}), "Scale default");
    check(s["sprite"]["fields"]["layer"]["type"] == "int", "Sprite layer type");
    check(s["light"]["fields"]["type"]["choices"] == json::array({"directional","point","spot"}), "Light types");
    check(s["skinnedMesh"]["fields"]["material"]["fields"]["shader"]["default"] == "skinned", "Skinned shader");
    check(s["skinnedMesh"]["fields"]["bones"]["fields"]["rotation"]["type"] == "vec3", "Bone offset schema");
    check(s["collider"]["fields"]["layer"]["max"] == 15 &&
          s["collider"]["fields"]["mask"]["default"] == 65535, "Layer and mask range");
    Scene scene;
    auto& actor = scene.createEntity("Actor");
    actor.add<SkinnedMeshRendererComponent>().bones["Head"].rotation = {10, 25, 0};
    auto& collider = actor.add<ColliderComponent>();
    collider.layer = 2;
    collider.mask = 5;
    SceneSerializer io(scene, fs::path{});
    const auto saved = io.serialize();
    std::string error;
    check(io.deserialize(saved, error) && io.serialize() == saved, "Layer masks and bone offsets survive a save");
    const auto* copy = scene.findByName("Actor");
    check(copy && copy->get<ColliderComponent>()->mask == 5 && copy->get<ColliderComponent>()->layer == 2 &&
          copy->get<SkinnedMeshRendererComponent>()->bones.at("Head").rotation == glm::vec3(10, 25, 0),
          "Restore the selected layer, mask and named bone");
    check(s["tilemap"]["fields"]["legend"]["fields"]["solid"]["default"] == false, "Map item schema");
    check(s["animation"]["fields"]["clips"]["fields"]["count"]["min"] == 1, "Clip bounds");
    check(entitySchema()["active"]["default"] == true, "What every entity has");
    {
        // Switched off things, lights and tile pictures in files.
        const std::string text = R"({"version":2,"entities":[
            {"id":"0000000000000001","name":"Menu","active":false,
             "meshRenderer":{"mesh":"primitive:cube","lods":[{"distance":15,"mesh":"model:assets/simple.glb"}]}},
            {"id":"0000000000000002","name":"Map","tilemap":{"rows":["#"],"legend":{"#":{"texture":"a/b.png","columns":4,"frame":3,"castShadows":false}}}},
            {"id":"0000000000000003","name":"Tune","audio":{"clip":"a.wav","persistent":true},"sprite":{"lit":false,"castShadows":true}},
            {"id":"0000000000000004","name":"Lamp","attach":{"bone":"Hand"},"levelHint":{"opens":true,"travel":[0,3,0]}},
            {"id":"0000000000000005","name":"Plain","sprite":{},"audio":{},"tilemap":{"rows":["#"],"legend":{"#":{"solid":true}}}}]})";
        Scene copy;
        SceneSerializer files(copy, fs::path{});
        check(files.deserialize(text, error) && files.warnings().empty(), "Read the new fields");
        const auto& lods = copy.findByName("Menu")->get<MeshRendererComponent>()->lods;
        check(lods.size() == 1 && lods[0].distance == 15 && lods[0].meshSource == "model:assets/simple.glb", "Read mesh levels");
        check(renameReferences(text, "assets/simple.glb", "assets/far.glb").find("model:assets/far.glb") != std::string::npos,
              "Renaming a model updates levels of detail");
        const auto& tile = copy.findByName("Map")->get<TilemapComponent>()->legend.at("#");
        check(!copy.findByName("Menu")->active() && tile.texturePath == "a/b.png" && tile.columns == 4 && tile.rows == 1 && tile.frame == 3 &&
                  copy.findByName("Tune")->get<AudioSourceComponent>()->persistent && copy.findByName("Lamp")->get<LevelHintComponent>()->travel.y == 3,
              "with their values");
        const auto written = files.serialize();
        check(files.deserialize(written, error) && files.serialize() == written && !copy.findByName("Menu")->activeSelf(), "Save them again");
        const auto entities = json::parse(written)["entities"];
        const auto& plain = entities[4];
        check(entities[0]["active"] == false && !plain.contains("active") && !plain["sprite"].contains("lit") && !plain["audio"].contains("persistent") &&
                  plain["tilemap"]["legend"]["#"] == json::parse(R"({"color":[1.0,1.0,1.0,1.0],"solid":true})"), "Defaults stay out of files");
        check(renameReferences(text, "a/b.png", "c.png").find("\"c.png\"") != std::string::npos, "Tile pictures follow a renamed file");
    }
    for (const auto& c : s) {
        check(!c["description"].empty(), "Component description");
        for (const auto& spec : c["fields"])
            check(spec.contains("type") && spec.contains("description"), "Field descriptions");
    }

    Entity active(1, "A"), dest(2, "B");
    active.add<CameraComponent>().primary = false;
    dest.add<CameraComponent>().nearClip = .2f;
    active.add<MeshRendererComponent>().material.uvScale = 4;
    dest.add<MeshRendererComponent>().material.uvScale = 2;
    dest.get<MeshRendererComponent>()->material.shininess = 49;
    active.add<LightComponent>();
    dest.add<LightComponent>();
    auto before = inspectEntity(active);
    active.get<CameraComponent>()->orthoSize = 17;
    active.get<CameraComponent>()->primary = true;
    active.get<MeshRendererComponent>()->material.uvScale = 1;
    active.remove<LightComponent>();
    active.add<UIComponent>().text = "Go";
    active.add<TilemapComponent>().legend["#"].frame = 2;
    copyInspectorFields(active, before, dest);
    check(dest.get<TilemapComponent>()->legend.at("#").frame == 2, "Copy a tile legend");
    check(dest.get<CameraComponent>()->orthoSize == 17 && dest.get<CameraComponent>()->nearClip == .2f,
          "Copy only edited fields");
    check(!dest.get<CameraComponent>()->primary, "Multi-edit leaves a single primary camera");
    check(dest.get<MeshRendererComponent>()->material.uvScale == 1 &&
          dest.get<MeshRendererComponent>()->material.shininess == 49, "Copy a reset field inside a material");
    check(!dest.has<LightComponent>() && dest.has<UIComponent>() && dest.get<UIComponent>()->text == "Go",
          "Copy additions and removals");
}

void validation(const fs::path& project) {
    const auto file = project / "scenes/main.scene";
    const auto broken = json::parse(R"({
        "version":2,
        "entities":[{"name":"Player","id":"000000000000a009",
            "transform":{"positon":[1,2,3],"scale":"big"},
            "gravityWell":{"strength":9},
            "meshRenderer":{"mesh":"model:assets/missing.glb","material":{"shader":"basik"}},
            "scripts":[{"type":"Typo","props":{}}]}]
    })");
    write(file, broken);
    const auto errors = checkProject(project, json::object());
    std::set<std::string> paths;
    for (const auto& e : errors) {
        check(e["severity"] == "error" && e["file"] == "scenes/main.scene", "Diagnostic location");
        check(e.contains("entity") && e["entity"]["name"] == "Player" && e["entity"]["id"] == "000000000000a009",
              "Diagnostic includes the entity");
        check(!e["message"].empty() && !e["suggestion"].empty(), "Diagnostic suggests a fix");
        if (e["path"] == "/transform/positon") check(e["suggestion"] == "position", "Closest field name");
        paths.insert(e["path"].get<std::string>());
    }
    check(errors.size() == 6 && paths == std::set<std::string>{"/transform/positon", "/transform/scale", "/gravityWell",
          "/meshRenderer/mesh", "/meshRenderer/material/shader", "/scripts/0/type"}, "Find six independent mistakes");

    json doc = json::parse(R"({"version":2,"entities":[{"id":"0000000000000001","name":"A",
        "scripts":[{"type":"Player","props":{"speed":"fast","targt":0}}],
        "follow":{"target":{"entity":"0000000000000002"}},
        "animation":{"clip":"bad","clips":{"jump":{"first":1,"count":3}}},
        "tilemap":{"rows":[".x","."],"legend":{}},
        "camera":{"near":2,"far":1}}]})");
    const auto scripts = json::parse(R"({"Player":{"fields":{"speed":{"type":"float"},"target":{"type":"entity"}}}})");
    auto issues = checkScene(project, "scenes/main.scene", doc, scripts);
    check(issues.size() == 8, "Detect invalid properties, reference, camera, clips and tiles");
    std::string codes;
    for (const auto& issue : checkScene(project, "scenes/main.scene", json::parse(R"({"version":2,"entities":[
            {"id":"0000000000000001","name":"Hero","active":"no","skinnedMesh":{}},
            {"id":"0000000000000002","name":"Sword","parent":"0000000000000001","attach":{"bone":"Hand"}},
            {"id":"0000000000000003","name":"Loose","attach":{"bone":"Hand"}},
            {"id":"0000000000000004","name":"Map","actve":false,
             "tilemap":{"rows":["#"],"legend":{"#":{"columns":4,"rows":2,"frame":8},"a":{"frame":0}}}}]})")))
        codes += issue["code"].get<std::string>() + (issue["suggestion"] == "active" ? "! " : " ");
    check(codes == "wrong-type no-bones unknown-component! invalid-frame ", "Report a wrong switch, a missing model, a typo and a frame beyond the sheet");
    doc["entities"][0]["id"] = nullptr;
    doc["entities"][0]["name"] = json::array();
    check(!checkScene(project, "bad.scene", doc).empty(), "Malformed name and id do not throw");

    auto settings = json::parse(R"({"input":{"jump":["Spce"],"move_x":{"pos":["D"]}},
                                    "shaders":[{"name":"x","vert":"v.vert","frag":"f.frag"}]})");
    write(project / "project.json", settings);
    write(file, json::parse(R"({"entities":[]})"));
    check(checkProject(project).size() == 4, "Check input names, axis fields and shader source paths");
    write(project / "project.json", json::object());
}

void tolerant(const fs::path& project) {
    const auto doc = json::parse(R"({
        "version":2,"customSettings":{"x":1},
        "entities":[{"id":"000000000000a009","name":"Player",
            "transform":{"positon":[1,2,3],"scale":"big"},
            "future":{"energy":99},
            "meshRenderer":{"material":{"roughness":0.4}},
            "scripts":[{"type":"Player","help":"extra","props":{"future":[9,true]}}],
            "tilemap":{"legend":{"X":{"solid":true,"slope":1}},"rows":["X"]}}]
    })");
    Scene scene;
    SceneSerializer reader(scene, project);
    std::string error;
    check(reader.deserialize(doc.dump(), error) && !reader.warnings().empty(), "Tolerant load reports problems");
    scene.entities().front()->transform().position = {2,3,4};
    const auto text = SceneSerializer(scene, project).serialize();
    const auto saved = json::parse(text);
    const auto& item = saved["entities"][0];
    check(saved["customSettings"] == doc["customSettings"], "Keep unknown top-level keys");
    check(item["future"]["energy"] == 99 && item["transform"]["positon"] == json::array({1,2,3}),
          "Keep unknown components and fields");
    check(item["meshRenderer"]["material"]["roughness"] == .4 && item["tilemap"]["legend"]["X"]["slope"] == 1,
          "Keep unknown fields inside materials and maps");
    check(item["scripts"][0]["help"] == "extra" && item["scripts"][0]["props"]["future"] == json::array({9,true}),
          "Keep unknown script fields and future property types");
    check(text.find("[2.0, 3.0, 4.0]") != std::string::npos, "Vectors stay on a single line");
    check(reader.deserialize(text, error) && reader.serialize() == text, "Unknown data remains stable");
    check(reader.deserialize(R"({"entities":[]})", error) && !json::parse(reader.serialize()).contains("customSettings"),
          "A fresh scene does not inherit old unknown fields");
}

void edits(const fs::path& project) {
    const auto file = project / "scenes/main.scene";
    const auto start = json::parse(R"({"version":2,"entities":[
        {"id":"0000000000000001","name":"A","transform":{"position":[1,2,3]}},
        {"id":"0000000000000002","name":"B","parent":"0000000000000001"}]})");
    write(file, start);
    const auto valid = json::parse(R"([
        {"entities":["A","B"],"patch":{"sprite":{"layer":5}}},
        {"entity":"A","path":"/transform/position/1","value":3},
        {"create":{"name":"C","camera":{}}}])");
    auto result = sceneEdit(project, {}, valid);
    if (!result.value("ok",false)) std::cerr << result.dump(2) << '\n';
    check(result["ok"] && result["entities"].size() == 3, "Commit a set of edits");
    const auto updated = read(file);
    const auto entities = sceneQuery(project, {}, json::array())["entities"];
    check(entities.size() == 3 && entities[0]["transform"]["position"][1] == 3 &&
          entities[0]["sprite"]["layer"] == 5 && entities[1]["sprite"]["layer"] == 5, "Select and edit many");
    check(sceneQuery(project, {}, "A")["entities"].size() == 1, "Read by name");
    check(sceneQuery(project, {}, "0000000000000002")["entities"][0]["name"] == "B", "Read by id");
    check(sceneQuery(project, {})["entities"][0].contains("components"), "Outline scene");
    check(sceneEdit(project, {}, json::parse(R"({"entity":"C","patch":{"active":false}})"))["ok"], "Switch an entity off");
    const auto outline = sceneQuery(project, {})["entities"][2];
    check(outline["active"] == false && outline["components"] == json::array({"camera"}), "The outline tells what is off");
    check(sceneEdit(project, {}, json::parse(R"({"entity":"C","path":"/active","value":null})"))["ok"] && read(file) == updated, "and on again");
    const auto bad = json::parse(R"([
        {"entity":"C","delete":true},
        {"entity":"A","path":"/transform/positon","value":[4,5,6]}])");
    check(!sceneEdit(project, {}, bad)["ok"] && read(file) == updated, "Invalid final edit aborts the whole operation");
    const auto remove = json::parse(R"({"entity":"A","delete":true})");
    check(!sceneEdit(project, {}, remove, nullptr, json::array({"2"}))["ok"] && read(file) == updated,
          "Removing a parent respects descendant locks");
    check(!sceneEdit(project, "../outside.scene", remove)["ok"], "Reject paths above project");
    check(sceneEdit(project, {}, remove)["ok"] && sceneQuery(project, {})["entities"].size() == 1,
          "Deletion removes descendants");
    check(tasks::undo(project)["ok"] && json::parse(read(file)) == start, "Quiet-time task can undo direct CLI edits");
}

} // namespace

int main() {
    char dir[] = "/tmp/vke-schema-XXXXXX";
    const fs::path project = ::mkdtemp(dir);
    fs::create_directories(project / "scenes");
    write(project / "project.json", json::object());
    schema();
    templates();
    validation(project);
    tolerant(project);
    edits(project);
    additions(project);
    fs::remove_all(project);
    return failures ? 1 : 0;
}
