// Renders small scenes without a window and checks the pixels. Models are
// built in memory, so that every expected color is known.
#include "Check.hpp"
#include "ProjectShaders.hpp"

#include <vke/SceneSerializer.hpp>
#include <vke/vke.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <unistd.h>

using namespace vke;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

fs::path scratch;

struct Picture {
    int w = 0, h = 0;
    std::string rgb;
    glm::vec3 at(int x, int y) const {
        const auto* p = reinterpret_cast<const unsigned char*>(&rgb[(y * w + x) * 3]);
        return glm::vec3(p[0], p[1], p[2]);
    }
    glm::mat4 camera{1};
    // Where a point in the world shows up, for a field of view of 60 degrees.
    glm::vec3 world(glm::vec3 point) const {
        const glm::vec3 p = glm::inverse(camera) * glm::vec4(point, 1);
        const float f = 1 / std::tan(glm::radians(30.f)) / -p.z;
        return near(p.x * f * float(h) / float(w) * .5f + .5f, .5f - p.y * f * .5f);
    }
    // The same in 2D, for a camera at the origin that shows 5 units up and down.
    glm::vec3 flat(float x, float y) const { return near(x / 10 * float(h) / float(w) + .5f, .5f - y / 10); }
    // A position from 0 to 1, averaged over a few pixels.
    glm::vec3 near(float x, float y) const {
        glm::vec3 sum(0);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) sum += at(int(x * w) + dx, int(y * h) + dy);
        return sum / 9.f;
    }
};

float luma(glm::vec3 c) { return glm::dot(c, glm::vec3(.299f, .587f, .114f)); }

class Stage : public Application {
public:
    using Application::Application;

    Entity& mesh(Primitive p, glm::vec3 position, glm::vec3 scale, glm::vec4 color = glm::vec4(1)) {
        auto& e = scene().createEntity("Mesh");
        e.transform().position = position;
        e.transform().scale = scale;
        auto& mr = e.add<MeshRendererComponent>();
        mr.mesh = renderer().primitive(p);
        mr.material.albedo = color;
        mr.material.specular = 0;
        return e;
    }
    Entity& camera(glm::vec3 position, glm::vec3 rotation = {}) {
        auto& e = scene().createEntity("Camera");
        e.transform().position = position;
        e.transform().rotation = rotation;
        e.add<CameraComponent>();
        return e;
    }
    LightComponent& light(LightComponent::Type type, glm::vec3 position, glm::vec3 rotation = {}) {
        auto& e = scene().createEntity("Light");
        e.transform().position = position;
        e.transform().rotation = rotation;
        auto& light = e.add<LightComponent>();
        light.type = type;
        return light;
    }
    Picture shoot(const std::string& name) {
        const auto file = scratch / (name + ".ppm");
        renderer().time = 0;
        renderer().screenshot(file.string());
        step(1.f / 60);
        std::ifstream in(file, std::ios::binary);
        std::string kind;
        Picture out;
        int range = 0;
        in >> kind >> out.w >> out.h >> range;
        in.get();
        const auto* lens = scene().primaryCamera();
        out.camera = lens->worldPose();
        out.rgb.resize(size_t(out.w) * out.h * 3);
        in.read(out.rgb.data(), std::streamsize(out.rgb.size()));
        if (!in) throw std::runtime_error("No picture for " + name);
        return out;
    }
    void clear() {
        renderer().waitIdle();
        scene().clear();
        renderer().clearColor = {0, 0, 0, 1};
        renderer().ambientLight = glm::vec3(1);
    }
};

// Writes a .glb from vertex data. Images are PPM files, which the loader's
// decoder reads like any other format.
class Glb {
public:
    json doc = {{"asset", {{"version", "2.0"}}}};

    int floats(const std::vector<float>& values, const char* type) {
        static const std::map<std::string, int> sizes = {{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}, {"MAT4", 16}};
        const int count = int(values.size()) / sizes.at(type);
        json accessor = {{"bufferView", bytes(values.data(), values.size() * 4)},
                         {"componentType", 5126}, {"count", count}, {"type", type}};
        doc["accessors"].push_back(accessor);
        return int(doc["accessors"].size()) - 1;
    }
    int joints(int vertices, int joint) {
        std::vector<uint8_t> values;
        for (int i = 0; i < vertices; ++i) values.insert(values.end(), {uint8_t(joint), 0, 0, 0});
        doc["accessors"].push_back({{"bufferView", bytes(values.data(), values.size())},
                                    {"componentType", 5121}, {"count", vertices}, {"type", "VEC4"}});
        return int(doc["accessors"].size()) - 1;
    }
    // A texture whose pixels come from a function of x and y.
    int texture(int size, const std::function<glm::ivec3(int, int)>& pixel) {
        std::string ppm = "P6\n" + std::to_string(size) + " " + std::to_string(size) + "\n255\n";
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                for (int c = 0; c < 3; ++c) ppm += char(pixel(x, y)[c]);
        doc["images"].push_back({{"bufferView", bytes(ppm.data(), ppm.size())}, {"mimeType", "image/png"}});
        doc["textures"].push_back({{"source", doc["images"].size() - 1}});
        return int(doc["textures"].size()) - 1;
    }
    // A unit square facing +Z, moved by `at`.
    json quad(glm::vec3 at, int material = -1) {
        std::vector<float> p, n, uv;
        for (glm::vec2 c : {glm::vec2{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}) {
            p.insert(p.end(), {at.x + c.x - .5f, at.y + c.y - .5f, at.z});
            n.insert(n.end(), {0, 0, 1});
            uv.insert(uv.end(), {c.x, 1 - c.y});
        }
        json primitive = {{"attributes", {{"POSITION", floats(p, "VEC3")}, {"NORMAL", floats(n, "VEC3")},
                                          {"TEXCOORD_0", floats(uv, "VEC2")}}}};
        if (material >= 0) primitive["material"] = material;
        return primitive;
    }
    std::string save(const std::string& name) {
        doc["buffers"] = {{{"byteLength", bin_.size()}}};
        std::string text = doc.dump();
        text.resize((text.size() + 3) / 4 * 4, ' ');
        const auto file = scratch / name;
        std::ofstream out(file, std::ios::binary);
        auto word = [&](uint32_t v) { out.write(reinterpret_cast<char*>(&v), 4); };
        word(0x46546C67); word(2); word(uint32_t(28 + text.size() + bin_.size()));
        word(uint32_t(text.size())); word(0x4E4F534A); out << text;
        word(uint32_t(bin_.size())); word(0x004E4942); out << bin_;
        return file.string();
    }

private:
    int bytes(const void* data, size_t size) {
        doc["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", bin_.size()}, {"byteLength", size}});
        bin_.append(static_cast<const char*>(data), size);
        bin_.resize((bin_.size() + 3) / 4 * 4);
        return int(doc["bufferViews"].size()) - 1;
    }
    std::string bin_;
};

// A square that hangs on one bone, with a clip for each given track of
// positions at 0, 1 and 2 seconds.
std::string puppet(const std::string& name, const std::map<std::string, std::pair<std::string, std::vector<float>>>& clips, float size = 1) {
    Glb glb;
    json primitive = glb.quad({0, 0, 0});
    primitive["attributes"]["JOINTS_0"] = glb.joints(6, 0);
    std::vector<float> weights;
    for (int i = 0; i < 6; ++i) weights.insert(weights.end(), {1, 0, 0, 0});
    primitive["attributes"]["WEIGHTS_0"] = glb.floats(weights, "VEC4");
    glb.doc["meshes"] = {{{"primitives", {primitive}}}};
    glb.doc["skins"] = {{{"joints", {1}}}};
    glb.doc["nodes"] = {{{"mesh", 0}, {"skin", 0}}, {{"name", "bone"}, {"scale", {size, size, size}}}};
    glb.doc["scenes"] = {{{"nodes", {0, 1}}}};
    const int times = glb.floats({0, 1, 2}, "SCALAR");
    for (const auto& [clip, track] : clips)
        glb.doc["animations"].push_back(
            {{"name", clip},
             {"samplers", {{{"input", times}, {"output", glb.floats(track.second, "VEC3")}, {"interpolation", track.first}}}},
             {"channels", {{{"sampler", 0}, {"target", {{"node", 1}, {"path", "translation"}}}}}}});
    return glb.save(name);
}

void stepKeys(Stage& stage) {
    const auto model = stage.renderer().loadSkinnedModel(puppet("keys.glb",
        {{"jump", {"STEP", {0, 0, 0, 1, 0, 0, 2, 0, 0}}}, {"slide", {"LINEAR", {0, 0, 0, 1, 0, 0, 2, 0, 0}}}}));
    auto x = [&](const char* clip, float time) { return model->jointGlobal(model->clipIndex(clip), time, 0)[3].x; };
    check(x("slide", .5f) == .5f && x("slide", 1.25f) == 1.25f, "Linear keys are blended");
    check(x("jump", .5f) == 0 && x("jump", .99f) == 0 && x("jump", 1) == 1 && x("jump", 1.9f) == 1 && x("jump", 2) == 2,
          "STEP keys hold until the next key");
    SkinnedMeshRendererComponent rig;
    rig.model = model;
    rig.play("jump", 0);
    rig.play("slide", 1);
    rig.advance(.5f);
    check(!rig.setBoneRotation("missing", {1, 0, 0}) && rig.bones.empty(), "Unknown bones are rejected");
    check(rig.setBoneRotation("bone", {0, 90, 0}), "Aim a bone halfway through a fade");
    const auto aimed = rig.joint("bone");
    check(std::abs(aimed[2].x - 1) < .001f && std::abs(aimed[3].x - .25f) < .001f,
          "Apply the full turn after blending, preserving the blended position");
    rig.setBoneRotation("bone", {0, 90, 0});
    check(rig.joint("bone") == aimed, "Repeated aiming never accumulates a turn");
    rig.advance(.75f);
    glm::mat4 palette[MAX_JOINTS];
    model->computePalette(rig.pose(), palette);
    check(std::abs(palette[0][2].x - 1) < .001f && std::abs(palette[0][3].x - 1.25f) < .001f,
          "The skin palette retains the turn as the animation continues");
    rig.setBoneRotation("bone", {});
    check(rig.bones.empty() && rig.joint("bone")[2].z == 1, "Clearing the offset restores the authored pose");
}

void missingShaders(Stage& stage) {
    Project project;
    std::ofstream(scratch / "broken.spv") << "not a shader at all, but long enough";
    project.shaders = {{"gone", "shaders/none.vert.spv", "shaders/none.frag.spv"},
                       {"broken", "shaders/basic.vert.spv", (scratch / "broken.spv").string()},
                       {"fine", "shaders/basic.vert.spv", "shaders/normal.frag.spv"}};
    project.hasPostProcess = true;
    project.postVert = project.postFrag = "shaders/none.spv";
    std::vector<std::string> reports;
    registerShaders(stage.renderer(), project, [&](const std::string& text) { reports.push_back(text); });
    const auto names = stage.renderer().shaderNames();
    auto known = [&](const char* name) { return std::find(names.begin(), names.end(), name) != names.end(); };
    check(reports.size() == 3 && known("fine") && !known("gone") && !known("broken"), "Broken shaders are reported, the rest load");
    stage.camera({0, 0, 3});
    stage.mesh(Primitive::Cube, {}, glm::vec3(1), {0, 1, 0, 1}).get<MeshRendererComponent>()->material.shader = "gone";
    const auto shot = stage.shoot("missing-shader");
    check(shot.near(.5f, .5f).g > 150 && shot.near(.5f, .5f).r < 10, "A missing shader falls back to basic");
}

// Two squares side by side: one with a red and green texture, a blue one.
std::string twoMaterials(const std::string& name, bool rigged) {
    Glb glb;
    const int texture = glb.texture(64, [](int x, int) { return x < 32 ? glm::ivec3(188, 0, 0) : glm::ivec3(0, 188, 0); });
    glb.doc["materials"] = {{{"name", "painted"}, {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", texture}}}}}},
                            {{"name", "plain"}, {"pbrMetallicRoughness", {{"baseColorFactor", {0, 0, 1, 1}}}}}};
    json parts = {glb.quad({-.5f, 0, 0}, 0), glb.quad({.5f, 0, 0}, 1)};
    glb.doc["nodes"] = {{{"mesh", 0}}, {{"name", "bone"}}};
    if (rigged) {
        std::vector<float> weights;
        for (int i = 0; i < 6; ++i) weights.insert(weights.end(), {1, 0, 0, 0});
        for (auto& part : parts) {
            part["attributes"]["JOINTS_0"] = glb.joints(6, 0);
            part["attributes"]["WEIGHTS_0"] = glb.floats(weights, "VEC4");
        }
        glb.doc["skins"] = {{{"joints", {1}}}};
        glb.doc["nodes"][0]["skin"] = 0;
    }
    glb.doc["meshes"] = {{{"primitives", parts}}};
    glb.doc["scenes"] = {{{"nodes", {0, 1}}}};
    return glb.save(name);
}

void modelTextures(Stage& stage) {
    auto close = [](glm::vec3 a, glm::vec3 b) { return glm::all(glm::lessThan(glm::abs(a - b), glm::vec3(6))); };
    stage.renderer().registerShader("toon", "shaders/toon.vert.spv", "shaders/toon.frag.spv");
    stage.camera({0, 0, 3});
    auto& fixed = stage.scene().createEntity("Static").add<MeshRendererComponent>();
    fixed.mesh = stage.renderer().loadModel(twoMaterials("two.glb", false));
    check(fixed.mesh->submeshes().size() == 2 && fixed.mesh->submeshes()[0].material == "painted", "A submesh for each material");
    auto look = [&](const std::string& name, glm::vec3 red, glm::vec3 green, glm::vec3 blue) {
        const auto shot = stage.shoot(name);
        const bool ok = close(shot.world({-.75f, 0, 0}), red) && close(shot.world({-.25f, 0, 0}), green) &&
                        close(shot.world({.5f, 0, 0}), blue);
        check(ok, ("Colors of " + name).c_str());
    };
    look("textured", {188, 0, 0}, {0, 188, 0}, {0, 0, 255});
    fixed.material.albedo = {1, 0, 1, 1};
    look("tinted", {188, 0, 0}, {0, 0, 0}, {0, 0, 255});
    fixed.material.albedo = glm::vec4(1);
    std::ofstream(scratch / "white.ppm", std::ios::binary) << "P6\n1 1\n255\n\xff\xff\xff";
    fixed.material.texture = stage.renderer().loadTexture((scratch / "white.ppm").string());
    look("replaced", glm::vec3(255), glm::vec3(255), {0, 0, 255});
    fixed.material.texture = nullptr;
    fixed.material.shader = "toon"; // reads no textures, so it gets them as vertex colors
    look("flat", {188, 0, 0}, {188, 0, 0}, {0, 0, 255});

    stage.clear();
    stage.camera({0, 0, 3});
    auto& rigged = stage.scene().createEntity("Rigged").add<SkinnedMeshRendererComponent>();
    rigged.model = stage.renderer().loadSkinnedModel(twoMaterials("rigged.glb", true));
    look("skinned", {188, 0, 0}, {0, 188, 0}, {0, 0, 255});
}

void normalMaps(Stage& stage) {
    stage.renderer().ambientLight = glm::vec3(0);
    stage.camera({0, 0, 2});
    auto& light = stage.light(LightComponent::Type::Directional, {});
    (void)light;
    Entity& sun = *stage.scene().findByName("Light");
    auto& mr = stage.scene().createEntity("Bumpy").add<MeshRendererComponent>();
    mr.material.specular = 0;
    auto lit = [&](const char* name, glm::ivec3 normal, glm::vec3 rotation) {
        Glb glb;
        glb.doc["materials"] = json::array({{{"normalTexture", {{"index", glb.texture(4, [&](int, int) { return normal; })}}}}});
        glb.doc["meshes"] = json::array({{{"primitives", json::array({glb.quad({0, 0, 0}, 0)})}}});
        glb.doc["nodes"] = json::array({{{"mesh", 0}}});
        mr.mesh = stage.renderer().loadModel(glb.save(std::string(name) + ".glb"));
        sun.transform().rotation = rotation;
        return luma(stage.shoot(name).near(.5f, .5f));
    };
    const glm::ivec3 right{218, 128, 218}, up{128, 218, 218};
    check(lit("right-from-right", right, {0, 45, 0}) > lit("right-from-left", right, {0, -45, 0}) + 100, "Red bends the normal along u");
    check(lit("up-from-above", up, {-45, 0, 0}) > lit("up-from-below", up, {45, 0, 0}) + 100, "Green bends the normal up in the image");
}

// A cube above a floor, with light coming down at an angle along x.
Entity& shadowScene(Stage& stage, LightComponent::Type type) {
    stage.renderer().ambientLight = glm::vec3(.05f);
    stage.camera({0, 9, 0}, {-90, 0, 0});
    stage.mesh(Primitive::Plane, {}, {12, 1, 12});
    auto& cube = stage.mesh(Primitive::Cube, {0, 2, 0}, glm::vec3(1));
    auto& light = stage.light(type, type == LightComponent::Type::Spot ? glm::vec3(4, 6, 0) : glm::vec3(0), {-45, 90, 0});
    light.range = 30;
    light.intensity = type == LightComponent::Type::Spot ? 3 : 1;
    light.outerAngle = 30;
    light.shadows = true;
    return cube;
}
const glm::vec3 inShadow{-2, 0, 0}, besides{-2, 0, 1.6f};

void sunShadow(Stage& stage) {
    Entity& cube = shadowScene(stage, LightComponent::Type::Directional);
    auto shot = stage.shoot("sun");
    check(luma(shot.world(inShadow)) < .5f * luma(shot.world(besides)), "The cube's shadow is darker than the floor beside it");
    // No speckles: the lit floor has one color, away from the edges.
    float low = 255, high = 0;
    for (float x = 1.5f; x < 3.5f; x += .1f)
        for (float z = -3; z < 3; z += .1f) {
            const float l = luma(shot.world({x, 0, z}));
            low = std::min(low, l);
            high = std::max(high, l);
        }
    check(high - low < 3, "No speckles on the lit floor");

    auto& mr = *cube.get<MeshRendererComponent>();
    mr.castShadows = false;
    shot = stage.shoot("sun-no-caster");
    check(std::abs(luma(shot.world(inShadow)) - luma(shot.world(besides))) < 3, "castShadows off");
    mr.castShadows = true;
    mr.visibility = Visibility::PortalViews;
    shot = stage.shoot("sun-own-body");
    check(luma(shot.world(inShadow)) < .5f * luma(shot.world(besides)), "The player's own body still casts a shadow");
    mr.visibility = Visibility::MainView;
    shot = stage.shoot("sun-view-model");
    check(std::abs(luma(shot.world(inShadow)) - luma(shot.world(besides))) < 3, "View models cast none");
    mr.visibility = Visibility::Everywhere;
    // A project's shader pair that was written before there were shadows.
    stage.renderer().registerShader("toon", "shaders/toon.vert.spv", "shaders/toon.frag.spv");
    mr.material.shader = "toon";
    shot = stage.shoot("sun-custom-shader");
    check(luma(shot.world(inShadow)) < .5f * luma(shot.world(besides)), "Custom shaders cast shadows");

    // Far away from everything else, with the widest map.
    mr.material.shader = "basic";
    stage.scene().createEntity("Far"); // keeps ids apart
    stage.mesh(Primitive::Cube, {150, 0, 0}, glm::vec3(1));
    shot = stage.shoot("sun-cascades");
    check(luma(shot.world(inShadow)) < .5f * luma(shot.world(besides)), "Shadows near the camera stay in a large scene");
}

void skinnedShadow(Stage& stage) {
    Entity& cube = shadowScene(stage, LightComponent::Type::Directional);
    cube.remove<MeshRendererComponent>();
    // Lies flat, and its clip moves it by 1 along x.
    cube.transform().rotation = {-90, 0, 0};
    auto& smr = cube.add<SkinnedMeshRendererComponent>();
    smr.model = stage.renderer().loadSkinnedModel(puppet("walk.glb", {{"walk", {"LINEAR", {0, 0, 0, 1, 0, 0, 2, 0, 0}}}}));
    smr.playing = false;
    smr.time = 1;
    const auto shot = stage.shoot("skinned-shadow");
    const float dark = luma(shot.world({-1, 0, 0})), start = luma(shot.world({-2.3f, 0, 0}));
    check(dark < .5f * start, "The shadow follows the animation");
}

void spotShadow(Stage& stage) {
    shadowScene(stage, LightComponent::Type::Spot);
    const auto shot = stage.shoot("spot");
    check(luma(shot.world(inShadow)) < .5f * luma(shot.world({-2, 0, 1.3f})), "Spot lights cast shadows");
}

// The camera looks into a portal on one side of a wall. The other end hangs
// above the floor with the shadow, far away.
void portalShadow(Stage& stage) {
    shadowScene(stage, LightComponent::Type::Directional);
    stage.scene().findByName("Camera")->transform() = Transform{};
    auto& camera = *stage.scene().findByName("Camera");
    camera.transform().position = {100, 0, 2};
    auto& near = stage.scene().createEntity("Near");
    near.transform().position = {100, 0, 0};
    auto& far = stage.scene().createEntity("Far");
    far.transform().position = {-1, 8, 0};
    far.transform().rotation = {90, 0, 0}; // +Z down
    near.add<PortalComponent>().target = far.uuid();
    far.add<PortalComponent>().target = near.uuid();
    for (auto* e : {&near, &far}) e->get<PortalComponent>()->size = {4, 3};
    const glm::mat4 back = glm::inverse(portalPassage(near, far));
    auto through = [&](const Picture& shot, glm::vec3 p) { return luma(shot.world(glm::vec3(back * glm::vec4(p, 1)))); };
    camera.get<CameraComponent>()->reversedDepth = true;
    auto shot = stage.shoot("portal");
    check(through(shot, inShadow) < .5f * through(shot, {-2, 0, 1.2f}) && through(shot, {-2, 0, 1.2f}) > 60,
          "Shadows are visible through a portal");
}

void largeScene(Stage& stage) {
    auto& r = stage.renderer();
    auto& camera = *stage.camera({0,0,4}).get<CameraComponent>();
    camera.reversedDepth = true;
    camera.nearClip = .01f;
    camera.farClip = 5000;
    auto& wall = *stage.mesh(Primitive::Cube, {}, {2,2,.1f}, {1,0,0,1}).get<MeshRendererComponent>();
    auto& far = *stage.mesh(Primitive::Sphere, {0,0,-3}, glm::vec3(1)).get<MeshRendererComponent>();
    far.lods.push_back({6, "primitive:cube", r.primitive(Primitive::Cube)});
    wall.occluder = true;
    check(stage.shoot("hidden").near(.5f,.5f).r > 200 && r.stats().objects == 1, "Skip the hidden bound");
    wall.occluder = false;
    stage.shoot("low-detail");
    check(r.stats().objects == 2 && r.stats().triangles == 24, "Use a simpler mesh at distance");
    far.lods.front().distance = 10;
    stage.shoot("high-detail");
    check(r.stats().triangles > 24, "Restore the near mesh");
    wall.material.cullBackFaces = true;
    r.ambientLight = glm::vec3(0);
    auto& sun = stage.light(LightComponent::Type::Directional, {});
    sun.layerMask = 2;
    check(stage.shoot("excluded").near(.5f,.5f).r < 10, "A light excludes the default layer");
    wall.lightLayer = 1;
    check(stage.shoot("included").near(.5f,.5f).r > 100, "Only the front of the lit wall faces the light");
    stage.clear();
    stage.camera({0,-3,0}, {90,0,0});
    auto& plane = *stage.mesh(Primitive::Plane, {}, glm::vec3(2)).get<MeshRendererComponent>();
    const float back = stage.shoot("two-sided").near(.5f,.5f).r;
    plane.material.cullBackFaces = true;
    check(back > 100 && stage.shoot("culled").near(.5f,.5f).r == 0, "Opt in to hiding a plane from below");
}

void surfaceData(Stage& stage) {
    auto& r = stage.renderer();
    r.registerShader("tagged", "shaders/instanced.vert.spv", "shaders/tagged.frag.spv");
    r.setPostProcessShader("shaders/surface.vert.spv", "shaders/surface.frag.spv", true);
    stage.camera({0,0,3}).get<CameraComponent>()->nearClip = .5f;
    auto& back = stage.mesh(Primitive::Cube, {0,0,0}, {3,2,.1f}).get<MeshRendererComponent>()->material;
    back.shader = "tagged";
    back.shininess = 64;
    auto& front = stage.mesh(Primitive::Cube, {0,0,1}, {1,1,.1f});
    front.transform().rotation.z = 25;
    auto& m = front.get<MeshRendererComponent>()->material;
    m.shader = "tagged";
    m.shininess = 201;
    auto& glass = stage.mesh(Primitive::Cube, {0,0,2}, {.3f,.3f,.1f}, {1,0,0,.4f});
    glass.get<MeshRendererComponent>()->material.transparent = true;
    const auto shot = stage.shoot("surface");
    const auto near = shot.world({0,0,1}), far = shot.world({1,0,0});
    check(near.r == 201 && far.r == 64 && near.g > far.g + 10, "Depth and tag of the nearest opaque surface under glass");
    bool exact = true;
    for (int y = 0; y < shot.h; ++y)
        for (int x = 0; x < shot.w; ++x) {
            const float id = shot.at(x,y).r;
            exact &= id == 0 || id == 64 || id == 201;
        }
    check(exact, "No averaged face IDs along diagonal edges");
    stage.scene().primaryCamera()->get<CameraComponent>()->reversedDepth = true;
    const auto reverse = stage.shoot("surface-reversed").world({0,0,1});
    check(reverse.r == near.r && std::abs(reverse.g - near.g) <= 1, "Reversed depth and filter camera agree");
    m.shader = "basic";
    check(stage.shoot("neutral").world({0,0,1}).r == 0, "Untagged surfaces occlude tags");
    // Reload between beginning the scene pass and drawing the scene.
    check(r.beginFrame() != VK_NULL_HANDLE, "Begin reload frame");
    r.setPostProcessShader("shaders/surface.vert.spv", "shaders/surface.frag.spv", true);
    r.renderScene(stage.scene());
    r.endFrame();
    r.setPostProcessEnabled(false);
    check(stage.shoot("surface-disabled").world({1,0,0}).r > 100, "Tagged shader also draws with the filter disabled");
}

void transparency(Stage& stage) {
    auto build = [&](bool glassFirst) {
        stage.clear();
        stage.camera({0, 0, 4});
        auto glass = [&] {
            stage.mesh(Primitive::Cube, {0, 0, 1}, {1, 1, .1f}, {0, 0, 1, .5f}).get<MeshRendererComponent>()->material.transparent = true;
        };
        auto solid = [&] { stage.mesh(Primitive::Cube, {0, 0, -1}, glm::vec3(1), {1, 0, 0, 1}); };
        auto green = [&] {
            stage.mesh(Primitive::Cube, {0, .5f, 0}, {1, 1, .1f}, {0, 1, 0, .5f}).get<MeshRendererComponent>()->material.transparent = true;
        };
        if (glassFirst) glass(), green(), solid();
        else solid(), green(), glass();
        return stage.shoot(glassFirst ? "glass-first" : "glass-last");
    };
    const auto a = build(true), b = build(false);
    check(a.rgb == b.rgb, "The order of creation does not matter");
    const auto red = a.near(.5f, .55f);
    check(red.r > 40 && red.b > 120 && red.g < 5, "The cube behind shows through the glass");
    const auto both = a.near(.5f, .45f);
    check(both.b > both.g && both.g > 20, "The nearer glass covers the farther one");
    const auto shadows = [&] {
        stage.clear();
        shadowScene(stage, LightComponent::Type::Directional).get<MeshRendererComponent>()->material.transparent = true;
        return stage.shoot("glass-shadow");
    }();
    check(std::abs(luma(shadows.world(inShadow)) - luma(shadows.world(besides))) < 3, "Transparent things cast no shadow");
}

void particles(Stage& stage) {
    stage.camera({0, 0, 4});
    stage.mesh(Primitive::Cube, {.8f, 0, 1}, {1, 1, .1f}, {0, 0, 1, 1});
    auto& effect = stage.scene().createEntity("Smoke").add<ParticleEmitterComponent>();
    effect.size = .5f;
    effect.color = {1, 1, 0, 1};
    effect.particles = {{{-.5f, 0, 0}, {}, 0}, {{.8f, 0, 0}, {}, 0}, {{-.5f, .8f, 0}, {}, .75f}};
    const auto shot = stage.shoot("particles");
    const auto fresh = shot.world({-.5f, 0, 0}), old = shot.world({-.5f, .8f, 0}), hidden = shot.world({.8f, 0, 1});
    check(fresh.r > 240 && fresh.g > 240 && fresh.b < 10, "Particles show their color in 3D");
    check(old.r > 40 && old.r < 90, "Particles fade with age");
    check(hidden.b > 240 && hidden.r < 10, "Things in front hide particles");
}

void culling(Stage& stage) {
    // The same shaders from another folder may put vertices anywhere, so
    // whatever uses them is always drawn. Both pictures have to be the same.
    for (const char* file : {"instanced.vert.spv", "basic.frag.spv"})
        fs::copy_file(assetPath("shaders") + "/" + file, scratch / file, fs::copy_options::overwrite_existing);
    std::ofstream out(scratch / "copy.vert.spv", std::ios::binary);
    out << std::ifstream(assetPath("shaders/basic.vert.spv"), std::ios::binary).rdbuf();
    out.close();
    stage.renderer().registerShader("copy", (scratch / "copy.vert.spv").string(), "shaders/basic.frag.spv");
    stage.renderer().ambientLight = glm::vec3(.2f);
    auto& camera = stage.camera({0, 0, 0});
    std::vector<Entity*> ring;
    for (int i = 0; i < 600; ++i) {
        const float a = float(i) * 2.4f, y = float(i % 21 - 10) * .7f, r = 3 + float(i % 7);
        ring.push_back(&stage.mesh(i % 2 ? Primitive::Cube : Primitive::Sphere, {r * std::sin(a), y, r * std::cos(a)},
                                   glm::vec3(.3f + .1f * float(i % 5)), glm::vec4(float(i % 3) * .5f, float(i % 5) * .25f, 1, 1)));
        ring.back()->transform().rotation = {float(i * 7), float(i * 13), 0};
    }
    auto& sun = stage.light(LightComponent::Type::Directional, {}, {-50, 30, 0});
    sun.shadows = true;
    auto& near = stage.scene().createEntity("Near");
    near.transform().position = {0, 0, -2};
    auto& far = stage.scene().createEntity("Far");
    far.transform().position = {0, 0, 4};
    near.add<PortalComponent>().target = far.uuid();
    far.add<PortalComponent>().target = near.uuid();
    for (float yaw : {0.f, 35.f, 200.f}) {
        camera.transform().rotation.y = yaw;
        auto shader = [&](const char* name) { for (auto* e : ring) e->get<MeshRendererComponent>()->material.shader = name; };
        shader("copy");
        const auto all = stage.shoot("all-" + std::to_string(int(yaw)));
        const auto everything = stage.renderer().stats();
        shader("basic");
        const auto some = stage.shoot("culled-" + std::to_string(int(yaw)));
        const auto fewer = stage.renderer().stats();
        check(all.rgb == some.rgb, "Skipping what is out of view changes nothing");
        check(fewer.objects < everything.objects * 2 / 3 && fewer.draws < 40, "Copies of a mesh share a draw");
    }
}

void manyLights(Stage& stage) {
    stage.renderer().ambientLight = glm::vec3(0);
    stage.camera({0, 0, 30});
    std::vector<glm::vec3> places;
    for (int i = 0; i < 40; ++i) {
        const glm::vec3 at{float(i % 8 - 4) * 3 + 1.5f, float(i / 8 - 2) * 3, 0};
        places.push_back(at);
        stage.mesh(Primitive::Cube, at, glm::vec3(1));
        auto& lamp = stage.light(LightComponent::Type::Point, at + glm::vec3(0, 0, 1.5f));
        lamp.range = 3;
        lamp.color = {float(i % 2), 1, float(i % 3) * .5f};
    }
    const auto shot = stage.shoot("many-lights");
    int lit = 0;
    for (int i = 0; i < 40; ++i) {
        const auto c = shot.world(places[i] + glm::vec3(0, 0, .5f));
        lit += c.g > 100 && (c.r > 100) == (i % 2 == 1);
    }
    check(lit == 40, "Each of 40 objects is lit by its own lamp");
}

void manyTextures(Stage& stage) {
    std::vector<std::shared_ptr<Texture>> all;
    for (int i = 0; i < 200; ++i) {
        const auto file = scratch / ("texture" + std::to_string(i) + ".ppm");
        std::ofstream(file, std::ios::binary) << "P6\n1 1\n255\n" << char(i) << char(i) << char(i);
        all.push_back(stage.renderer().loadTexture(file.string()));
    }
    check(all.back()->width() == 1, "200 textures at the same time");
}

// The upper edge of a sprite must not show the color of its lower edge.
void spriteEdges(Stage& stage) {
    const auto file = scratch / "edges.ppm";
    std::ofstream out(file, std::ios::binary);
    out << "P6\n4 4\n255\n";
    for (int i = 0; i < 16; ++i) out << (i < 8 ? std::string("\0\0\xff", 3) : std::string("\xff\0\0", 3));
    out.close();
    stage.scene().is2D = true;
    stage.camera({0, 0, 0});
    auto& e = stage.scene().createEntity("Sprite");
    e.transform().scale = {8, 8, 1};
    e.add<SpriteComponent>().texture = stage.renderer().loadTexture(file.string());
    const Picture p = stage.shoot("edges");
    stage.scene().is2D = false;
    check(p.at(160, 26).r < 3 && p.at(160, 26).b > 250, "The upper edge has only its own color");
    check(p.at(160, 213).r > 250 && p.at(160, 213).b < 3, "and so has the lower one");
}

// Each tile shows its own part of one picture.
void tilePictures(Stage& stage) {
    const auto file = scratch / "tiles.ppm";
    std::ofstream out(file, std::ios::binary);
    out << "P6\n16 8\n255\n";
    const std::string colors[] = {{"\xff\0\0", 3}, {"\0\xff\0", 3}, {"\0\0\xff", 3}, {"\xff\xff\xff", 3}, // four in a row, then
                                  {"\xff\xff\0", 3}, {"\0\xff\xff", 3}, {"\xff\0\xff", 3}, {"\0\0\0", 3}};
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) out << colors[y / 4 * 4 + x / 4];
    out.close();
    stage.scene().is2D = true;
    stage.camera({0, 0, 0});
    auto& e = stage.scene().createEntity("Map");
    e.transform().position = {-2, 1, 0};
    auto& map = e.add<TilemapComponent>();
    map.rows = {"rrrb", "g.yp"};
    const auto tile = [&](int frame, glm::vec4 tint = glm::vec4(1)) {
        Tile t;
        t.color = tint;
        t.texture = stage.renderer().loadTexture(file.string());
        t.columns = 4, t.rows = 2, t.frame = frame;
        return t;
    };
    map.legend = {{"r", tile(0)}, {"g", tile(1)}, {"b", tile(2)}, {"y", tile(4, {1, .5f, 1, 1})}, {"p", {{.5f, 0, .5f, 1}}}};
    auto shot = stage.shoot("tiles");
    const auto is = [&](float x, float y, glm::vec3 color) { return glm::length(shot.flat(x, y) - color) < 8; };
    check(is(-2, 1, {255, 0, 0}) && is(-1, 1, {255, 0, 0}) && is(-.55f, 1.4f, {255, 0, 0}) && is(1, 1, {0, 0, 255}), "Tiles in a row repeat their picture");
    check(is(-2, 0, {0, 255, 0}) && is(0, 0, {255, 128, 0}) && is(1, 0, {128, 0, 128}) && is(-1, 0, {0, 0, 0}),
          "Frames of the second row, a tint, a plain color and a hole");
    check(is(-2.45f, .55f, {255, 0, 0}) && is(-2.45f, .45f, {0, 255, 0}), "Nothing of the next frame at the edges");
    check(stage.renderer().stats().objects == 7 && stage.renderer().stats().triangles == 14, "One quad for each picture");

    // A map much larger than the view, turned: what is left out is not seen.
    map.rows.assign(300, std::string(300, 'r'));
    e.transform().position = {-90, 120, 0};
    e.transform().rotation.z = 20;
    shot = stage.shoot("tiles-large");
    bool full = true;
    for (float x = -6.4f; x < 6.5f; x += .4f)
        for (float y = -4.8f; y < 4.9f; y += .4f) full &= is(x, y, {255, 0, 0});
    check(full && stage.renderer().stats().objects < 500, "Only tiles in view are drawn, and all of those");
    stage.scene().is2D = false;
}

// A lamp above a white floor, with a hedge between it and a part of the floor.
void spriteLights(Stage& stage) {
    stage.scene().is2D = true;
    stage.renderer().ambientLight = glm::vec3(0);
    stage.camera({0, 0, 0});
    const auto sprite = [&](glm::vec3 position, glm::vec3 scale) -> SpriteComponent& {
        auto& e = stage.scene().createEntity("Sprite");
        e.transform().position = position;
        e.transform().scale = scale;
        return e.add<SpriteComponent>();
    };
    sprite({0, 0, 0}, {20, 12, 1}).layer = -5;
    auto& hedges = stage.scene().createEntity("Hedge");
    hedges.transform().position = {-1, 1, 0};
    auto& map = hedges.add<TilemapComponent>();
    map.rows = {"###"};
    map.legend["#"] = {{1, 1, 1, 1}, true};
    auto shot = stage.shoot("light-none");
    check(luma(shot.flat(0, 3)) > 250, "Without a light a scene looks as it was drawn");

    auto& lamp = stage.light(LightComponent::Type::Point, {0, -2, 0});
    auto& holder = *stage.scene().findByName("Light");
    lamp.range = 14;
    lamp.shadows = true;
    shot = stage.shoot("light");
    const auto bright = [&](float x, float y) { return luma(shot.flat(x, y)); };
    check(bright(0, -1.5f) > 240 && bright(0, 0) > 200 && bright(0, 0) < bright(0, -1.5f) && bright(6, -4.5f) < bright(3, -3), "Light fades with the distance");
    check(bright(1.2f, 3) < 5 && bright(-3, 3) > 60 && bright(0, 1) > 150 && bright(4, 2) > 60, "A shadow behind the hedge, which is lit itself");
    holder.transform().position = {5, -2, 0};
    shot = stage.shoot("light-moved");
    check(bright(1.2f, 3) > 60 && bright(-3, 3) < 5, "Moving the light moves the shadow");
    check(bright(-4, 0) > 40, "and nothing else gets dark");
    lamp.shadows = false;
    shot = stage.shoot("light-no-shadow");
    check(bright(-3, 3) > 20, "Shadows can be off");
    lamp.shadows = true;

    auto& glowing = sprite({-3, 3, 0}, {1, 1, 1});
    glowing.lit = false;
    glowing.color = {1, .5f, 0, 1};
    auto& moon = stage.light(LightComponent::Type::Directional, {});
    moon.color = {0, 0, 1};
    moon.intensity = .25f;
    shot = stage.shoot("light-ambient");
    check(glm::length(shot.flat(-3, 3) - glm::vec3(255, 128, 0)) < 8, "What glows is not changed by lights");
    const auto night = shot.flat(-4, 3.8f);
    check(night.r < 5 && std::abs(night.b - 255 * std::pow(.25f, 1 / 2.2f)) < 4, "A directional light is the light of the whole scene");
    moon.intensity = 0;

    lamp.type = LightComponent::Type::Spot;
    lamp.innerAngle = 20;
    lamp.outerAngle = 25;
    holder.transform().position = {-5, -3, 0};
    shot = stage.shoot("light-spot");
    check(bright(-1, -3) > 100 && bright(-5, -1) < 5 && bright(-6.3f, -3) < 5, "A spot light shines along X");
    holder.transform().rotation.z = 90;
    shot = stage.shoot("light-spot-up");
    check(bright(-1, -3) < 5 && bright(-5, 0) > 100, "and turns with its entity");

    // Values by mistake: a place that is no number, and less than no light.
    holder.transform().position.x = NAN;
    shot = stage.shoot("light-nowhere");
    check(bright(-5, 0) < 5 && shot.flat(-3, 3).r > 250, "A light without a place shines nowhere");
    holder.transform().position.x = -5;
    lamp.intensity = -1;
    shot = stage.shoot("light-negative");
    check(bright(-5, 0) < 5 && shot.flat(-3, 3).r > 250, "and there is nothing darker than dark");

    stage.scene().forAll<LightComponent>([](Entity& e, LightComponent&) { e.setActive(false); });
    shot = stage.shoot("light-off");
    check(bright(-5, 0) < 5, "It is dark when all lights are switched off");
    stage.scene().is2D = false;
}

// A thing in the hand of a character that blends from one clip to another.
void boneAttachments(Stage& stage) {
    const std::vector<float> zero(9, 0.f), two = {2, 0, 0, 2, 0, 0, 2, 0, 0};
    const auto file = puppet("hand.glb", {{"high", {"LINEAR", two}}, {"low", {"LINEAR", zero}}}, .01f);
    stage.camera({1, 0, 6});
    auto& hero = stage.scene().createEntity("Hero");
    hero.transform().position = {0, .5f, 0};
    auto& rig = hero.add<SkinnedMeshRendererComponent>();
    rig.model = stage.renderer().loadSkinnedModel(file);
    rig.play("low", 0);
    auto& sword = stage.mesh(Primitive::Cube, {0, .5f, 0}, glm::vec3(.4f), {0, 1, 0, 1});
    stage.scene().setParent(sword, &hero, false);
    sword.add<BoneAttachmentComponent>().bone = "bone";
    auto& gem = stage.scene().createEntity("Gem");
    gem.transform().position = {0, 1, 0};
    stage.scene().setParent(gem, &sword, false);
    const auto at = [&](Entity& e, glm::vec3 p) { return glm::distance(e.worldPosition(), p) < .001f; };
    stage.step(1.f / 60);
    check(at(sword, {0, 1, 0}) && at(gem, {0, 1.4f, 0}), "The hand carries the thing at its offset, whatever the size of the bone");
    rig.play("high", 1);
    float last = 0;
    bool even = true;
    for (int i = 1; i <= 30; ++i) {
        stage.step(1.f / 60, i % 2);
        const glm::vec3 p = sword.worldPosition();
        even &= at(sword, {rig.joint("bone")[3].x, 1, 0}) && p.x > last;
        last = p.x;
    }
    check(even && std::abs(last - 1) < .01f, "It follows through the whole transition");
    const auto shot = stage.shoot("attached");
    check(shot.world({sword.worldPosition().x, 1, .2f}).g > 200 && shot.world({0, 1, .2f}).g < 10, "and is drawn there");
    rig.setBoneRotation("bone", {0, 0, 90});
    stage.step(1.f / 60);
    check(at(sword, rig.joint("bone")[3] + glm::vec4(-.5f, .5f, 0, 0)), "It turns with the bone");
    check(sword.transform().position == glm::vec3(0, .5f, 0) && std::abs(glm::length(glm::vec3(sword.worldMatrix()[0])) - .4f) < 1e-4f,
          "and keeps its own offset and size");

    sword.setWorldPosition({5, 5, 5});
    check(at(sword, {5, 5, 5}), "Place it in the world");
    const auto pose = sword.worldMatrix();
    stage.scene().setParent(sword, nullptr);
    stage.step(1.f / 60);
    check(glm::distance(sword.worldPosition(), glm::vec3(pose[3])) < .001f && !sword.parent(), "Dropped, it stays where it was");
    stage.scene().setParent(sword, &hero, false);
    sword.transform().position = {0, 0, 0};
    sword.get<BoneAttachmentComponent>()->bone = "none";
    stage.step(1.f / 60);
    check(at(sword, hero.worldPosition()), "Without such a bone it follows its parent");
    sword.get<BoneAttachmentComponent>()->bone = "bone";
    stage.step(1.f / 60);
    sword.remove<BoneAttachmentComponent>();
    check(at(sword, hero.worldPosition()), "Removing the component lets go");
}

// Entity::setActive for all that is drawn.
void switchedOff(Stage& stage) {
    stage.renderer().ambientLight = glm::vec3(0);
    stage.camera({0, 0, 5});
    auto& room = stage.scene().createEntity("Room");
    auto& cube = stage.mesh(Primitive::Cube, {0, 0, 0}, glm::vec3(1));
    auto& behind = stage.mesh(Primitive::Cube, {0, 0, -3}, glm::vec3(4), {1, 0, 0, 1});
    stage.light(LightComponent::Type::Directional, {});
    auto& lamp = *stage.scene().findByName("Light");
    auto& smoke = stage.scene().createEntity("Smoke");
    auto& effect = smoke.add<ParticleEmitterComponent>();
    effect.size = 1;
    effect.particles = {{{1.2f, 0, 0}, {}, 0}};
    for (Entity* e : {&cube, &lamp, &smoke}) stage.scene().setParent(*e, &room);
    auto shot = stage.shoot("on");
    check(shot.near(.5f, .5f).g > 200 && shot.world({1.2f, 0, 0}).g > 100, "Everything is on");
    cube.setActive(false);
    shot = stage.shoot("cube-off");
    check(shot.near(.5f, .5f).r > 200 && shot.near(.5f, .5f).g < 10, "Without the cube, what is behind it");
    room.setActive(false);
    shot = stage.shoot("room-off");
    check(luma(shot.near(.5f, .5f)) < 5 && luma(shot.world({1.2f, 0, 0})) < 5, "Without its parent, the lamp and the smoke are gone too");
    room.setActive(true);
    shot = stage.shoot("room-on");
    check(shot.near(.5f, .5f).r > 200 && shot.near(.5f, .5f).g < 10, "The cube is still off by itself");
    auto& other = stage.camera({0, 0, -20}, {0, 180, 0});
    stage.scene().findByName("Camera")->setActive(false);
    check(stage.scene().primaryCamera() == &other, "Switching a camera off leaves the view to the next one");
    (void)behind;
}

void animationBlending(Stage& stage) {
    // "low" holds the bone at x = 0, "high" at x = 2.
    const std::vector<float> zero(9, 0.f), two = {2, 0, 0, 2, 0, 0, 2, 0, 0};
    const auto file = puppet("blend.glb", {{"high", {"LINEAR", two}}, {"low", {"LINEAR", zero}}, {"slide", {"LINEAR", {0, 0, 0, 1, 0, 0, 2, 0, 0}}}});
    stage.camera({1, 0, 5});
    auto& smr = stage.scene().createEntity("Puppet").add<SkinnedMeshRendererComponent>();
    smr.model = stage.renderer().loadSkinnedModel(file);
    auto x = [&] { return smr.joint("bone")[3].x; };
    smr.play("low", 0);
    check(x() == 0 && !smr.play("missing") && smr.clip == smr.model->clipIndex("low"), "Unknown clips change nothing");
    smr.play("high", 1);
    check(x() == 0, "A fade starts from the clip before");
    smr.advance(.25f);
    check(std::abs(x() - .5f) < .001f, "A quarter of the way after a quarter of the fade");
    // On screen the square is in between as well: 1.5 +- 0.5 after three quarters.
    smr.advance(.5f);
    smr.playing = false;
    const auto shot = stage.shoot("blend");
    check(shot.world({1.5f, 0, 0}).r > 200 && shot.world({.7f, 0, 0}).r < 10 && shot.world({2.3f, 0, 0}).r < 10,
          "The blended pose lies between the clips");
    smr.playing = true;
    smr.play("low", 1); // before the first fade has ended
    check(std::abs(x() - 1.5f) < .001f, "Interrupting a fade does not jump");
    smr.advance(1);
    check(x() == 0 && smr.fading.empty(), "The end of a fade is the new clip alone");

    smr.states = {{"idle", {"low"}}, {"run", {"high", 1, .5f}}, {"jump", {"slide", 2, 0, false, "idle"}}};
    smr.state = "idle";
    smr.advance(0);
    check(smr.current == "idle" && x() == 0, "The scene's state is entered without a fade");
    check(smr.setState("run") && !smr.setState("fly") && smr.current == "run", "Only known states");
    smr.advance(.25f);
    smr.setState("run");
    check(std::abs(x() - 1) < .001f, "Repeating a state does not restart its fade");
    smr.setState("jump");
    smr.advance(.5f);
    check(x() == 1 && smr.current == "jump", "A state has its own speed");
    smr.advance(.6f);
    check(smr.current == "idle" && smr.state == "idle", "A clip without loop leads to the next state");
    smr.advance(1);
    check(x() == 0, "And blends into it");
}

// A scene file with the new fields comes back the same, and one without them
// gets none of them.
void sceneFields(Stage& stage) {
    twoMaterials("two.glb", false);
    puppet("walk.glb", {{"walk", {"LINEAR", {0, 0, 0, 1, 0, 0, 2, 0, 0}}}});
    const std::string text = R"({"version": 2, "entities": [
        {"id": "1", "name": "Hero", "skinnedMesh": {"model": "walk.glb", "state": "go",
            "states": {"go": {"clip": "walk", "speed": 0.5, "fade": 0.1, "loop": true, "next": ""}}}},
        {"id": "2", "name": "Glass", "meshRenderer": {"mesh": "primitive:cube", "castShadows": false,
            "material": {"transparent": true}}},
        {"id": "3", "name": "Sun", "light": {"type": "directional", "shadows": true}},
        {"id": "4", "name": "Plain", "meshRenderer": {"mesh": "model:two.glb"}, "light": {"type": "spot"}}]})";
    stage.renderer().setAssetRoot(scratch.string());
    std::string error;
    SceneSerializer io(stage.scene(), stage.renderer());
    check(io.deserialize(text, error) && io.warnings().empty(), "Load the new fields");
    const auto& hero = *stage.scene().findByName("Hero")->get<SkinnedMeshRendererComponent>();
    check(hero.current == "go" && hero.states.at("go").speed == .5f, "Characters start in their state");
    const json saved = json::parse(io.serialize());
    stage.renderer().setAssetRoot("");
    std::map<std::string, json> entities;
    for (const auto& e : saved.at("entities")) entities[e.at("name")] = e;
    check(entities["Hero"]["skinnedMesh"]["states"]["go"]["clip"] == "walk" && entities["Hero"]["skinnedMesh"]["clip"] == "" &&
              entities["Glass"]["meshRenderer"]["castShadows"] == false &&
              entities["Glass"]["meshRenderer"]["material"]["transparent"] == true && entities["Sun"]["light"]["shadows"] == true,
          "Save the new fields");
    const auto& plain = entities["Plain"];
    check(!plain["light"].contains("shadows") && !plain["meshRenderer"].contains("castShadows") &&
              !plain["meshRenderer"]["material"].contains("transparent"), "Defaults stay out of files");
}

// 2000 columns, boxes and balls on a wide floor under a low sun. Not a test:
// run `rendering-tests bench` to get the times for this computer.
class Bench : public Stage {
public:
    using Stage::Stage;
    using Clock = std::chrono::steady_clock;
    Clock::time_point began;

    void onGui() override { began = Clock::now(); } // the wait for the screen is over
    void onStart() override {
        clear();
        renderer().ambientLight = {.12f, .13f, .17f};
        renderer().clearColor = {.45f, .6f, .8f, 1};
        camera({0, 6, 30}, {-12, 0, 0});
        mesh(Primitive::Plane, {}, {400, 1, 400}, {.5f, .5f, .45f, 1});
        for (int i = 0; i < 2000; ++i) {
            const float x = float(i % 50 - 25) * 3 + float(i * 7 % 10) * .1f, z = float(i / 50 - 30) * 3 + float(i * 3 % 10) * .1f;
            const float height = i % 3 == 0 ? 3.f : 1.f;
            mesh(i % 3 == 1 ? Primitive::Sphere : Primitive::Cube, {x, height / 2, z}, {1, height, 1},
                 {float(i % 4) * .2f + .3f, float(i % 5) * .15f + .3f, float(i % 7) * .1f + .3f, 1});
        }
        light(LightComponent::Type::Directional, {}, {-32, 40, 0}).shadows = true;
    }
};

void bench() {
    AppConfig config;
    config.width = 1920;
    config.height = 1080;
    config.editor = false;
    config.gui = true;
    Bench app(config);
    app.start();
    auto& camera = *app.scene().findByName("Camera");
    std::vector<double> work, frames;
    for (int i = 0; i < 400; ++i) {
        camera.transform().rotation.y = 20 * std::sin(float(i) * .02f);
        const auto start = Bench::Clock::now();
        app.step(1.f / 60);
        app.renderer().waitIdle();
        const auto end = Bench::Clock::now();
        if (i < 40) continue;
        work.push_back(std::chrono::duration<double, std::milli>(end - app.began).count());
        frames.push_back(std::chrono::duration<double, std::milli>(end - start).count());
    }
    std::sort(work.begin(), work.end());
    std::sort(frames.begin(), frames.end());
    const auto& stats = app.renderer().stats();
    const auto size = app.renderer().swapchain().extent();
    std::cout << app.renderer().context().properties.deviceName << ", " << size.width << "x" << size.height
              << ": CPU and GPU one after the other " << work[work.size() / 2] << " ms (99% below " << work[work.size() * 99 / 100]
              << "), frame " << frames[frames.size() / 2] << " ms, " << stats.objects << " objects in " << stats.draws << " draws\n";
    app.shoot("bench");
    app.finish();
}

} // namespace

int main(int argc, char** argv) {
    setenv("VKE_HEADLESS", "1", 0); // bench may want a real screen
    try { // only a missing driver is a reason to skip
        Window window(64, 64, "probe");
        VulkanContext context(window);
    } catch (const std::exception& ex) {
        std::cerr << "Skipped, no headless Vulkan: " << ex.what() << '\n';
        return 77;
    }
    scratch = fs::temp_directory_path() / ("vke-rendering-" + std::to_string(getpid()));
    fs::create_directories(scratch);
    const std::pair<const char*, void (*)(Stage&)> cases[] = {
        {"largeScene", largeScene}, {"surfaceData", surfaceData}, {"stepKeys", stepKeys}, {"missingShaders", missingShaders}, {"modelTextures", modelTextures},
        {"normalMaps", normalMaps}, {"sunShadow", sunShadow}, {"skinnedShadow", skinnedShadow}, {"spotShadow", spotShadow},
        {"portalShadow", portalShadow}, {"transparency", transparency}, {"particles", particles}, {"culling", culling},
        {"manyLights", manyLights}, {"manyTextures", manyTextures}, {"spriteEdges", spriteEdges},
        {"tilePictures", tilePictures}, {"spriteLights", spriteLights}, {"boneAttachments", boneAttachments}, {"switchedOff", switchedOff},
        {"animationBlending", animationBlending}, {"sceneFields", sceneFields}};
    try {
        if (argc > 1 && !std::strcmp(argv[1], "bench")) {
            bench();
            return 0;
        }
        AppConfig config;
        config.width = 320;
        config.height = 240;
        config.editor = false;
        Stage stage(config);
        stage.start();
        for (const auto& [name, run] : cases) {
            if (argc > 1 && std::strcmp(argv[1], name)) continue;
            const int before = failures;
            stage.clear();
            run(stage);
            std::cout << (failures == before ? "ok      " : "FAILED  ") << name << '\n';
        }
        stage.finish();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
    if (!std::getenv("VKE_KEEP")) fs::remove_all(scratch);
    else std::cout << "Pictures are in " << scratch << '\n';
    return failures != 0;
}
