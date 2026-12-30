// Renders small scenes without a window and checks the pixels. Models are
// built in memory, so that every expected color is known.
#include "Check.hpp"
#include "ProjectShaders.hpp"

#include <vke/vke.hpp>

#include <nlohmann/json.hpp>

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
        renderer().screenshot(file.string());
        step(1.f / 60);
        std::ifstream in(file, std::ios::binary);
        std::string kind;
        Picture out;
        int range = 0;
        in >> kind >> out.w >> out.h >> range;
        in.get();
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
    json doc = {{"asset", {{"version", "2.0"}}}, {"scene", 0}};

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
std::string puppet(const std::string& name, const std::map<std::string, std::pair<std::string, std::vector<float>>>& clips) {
    Glb glb;
    json primitive = glb.quad({0, 0, 0});
    primitive["attributes"]["JOINTS_0"] = glb.joints(6, 0);
    std::vector<float> weights;
    for (int i = 0; i < 6; ++i) weights.insert(weights.end(), {1, 0, 0, 0});
    primitive["attributes"]["WEIGHTS_0"] = glb.floats(weights, "VEC4");
    glb.doc["meshes"] = {{{"primitives", {primitive}}}};
    glb.doc["skins"] = {{{"joints", {1}}}};
    glb.doc["nodes"] = {{{"mesh", 0}, {"skin", 0}}, {{"name", "bone"}}};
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

} // namespace

int main(int argc, char** argv) {
    setenv("VKE_HEADLESS", "1", 1);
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
        {"stepKeys", stepKeys}, {"missingShaders", missingShaders}};
    try {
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
