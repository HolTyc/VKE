#include "Pictures.hpp"

#include "SceneJson.hpp"
#include <vke/Application.hpp>
#include <vke/File.hpp>
#include <imgui.h>
#include <png.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <unistd.h>

namespace tools {
namespace fs = std::filesystem;
using namespace vke;

namespace {
void convert(const fs::path& ppm, const fs::path& path) {
    std::ifstream input(ppm, std::ios::binary);
    std::string kind;
    int w, h, range;
    if (!(input >> kind >> w >> h >> range) || kind != "P6" || w < 1 || h < 1 ||
        w > 16384 || h > 16384 || range != 255 || input.get() != '\n')
        throw std::runtime_error("Renderer did not produce an RGB frame");
    std::vector<unsigned char> data(size_t(w) * h * 3);
    if (!input.read(reinterpret_cast<char*>(data.data()), data.size()))
        throw std::runtime_error("Incomplete RGB frame");
    png_image png{};
    png.version = PNG_IMAGE_VERSION;
    png.width = w;
    png.height = h;
    png.format = PNG_FORMAT_RGB;
    png_alloc_size_t size = 0;
    if (!png_image_write_to_memory(&png, nullptr, &size, 0, data.data(), 0, nullptr))
        throw std::runtime_error(png.message);
    std::string bytes(size, '\0'), error;
    if (!png_image_write_to_memory(&png, bytes.data(), &size, 0, data.data(), 0, nullptr))
        throw std::runtime_error(png.message);
    bytes.resize(size);
    if (!writeFileAtomic(path, bytes, error)) throw std::runtime_error(error);
}

glm::mat4 projection(Application& game, float aspect) {
    auto& scene = game.scene();
    Entity* camera = scene.find(game.renderer().cameraOverride());
    if (!camera) camera = scene.primaryCamera();
    auto* c = camera ? camera->get<CameraComponent>() : nullptr;
    if (scene.is2D) {
        const float h = c ? std::max(.01f, c->orthoSize) : 5;
        auto proj = glm::ortho(-aspect * h, aspect * h, -h, h, -1.f, 1.f);
        proj[1][1] *= -1;
        return camera ? glm::translate(proj, -glm::vec3(camera->worldMatrix(true)[3])) : proj;
    }
    const auto view = c ? glm::inverse(camera->worldPose()) :
                           glm::lookAt(glm::vec3(4,4,8), glm::vec3(0), glm::vec3(0,1,0));
    auto p = glm::perspective(glm::radians(c ? c->fov : 60.f), aspect,
                              c ? c->nearClip : .1f, c ? c->farClip : 500.f);
    p[1][1] *= -1;
    return p * view;
}
} // namespace

void overlay(Application& game) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const auto size = ImGui::GetIO().DisplaySize;
    const auto vp = projection(game, size.x / size.y);
    auto point = [&](glm::vec3 v, ImVec2& p) {
        const auto q = vp * glm::vec4(v, 1);
        if (q.w < .001f || (!game.scene().is2D && (q.z < 0 || q.z > q.w))) return false;
        p = {(q.x / q.w + 1) * size.x * .5f, (q.y / q.w + 1) * size.y * .5f};
        return std::isfinite(p.x) && std::isfinite(p.y);
    };
    for (const auto& ptr : game.scene().entities()) {
        auto& e = *ptr;
        if (e.name.starts_with("__") || e.has<CameraComponent>()) continue;
        const bool flat = game.scene().is2D;
        const auto model = e.worldMatrix(flat);
        ImVec2 label;
        if (point(glm::vec3(model[3]), label)) {
            const auto text = ImGui::CalcTextSize(e.name.c_str());
            const ImVec2 at(label.x - text.x * .5f, label.y - text.y - 5);
            dl->AddRectFilled({at.x - 3, at.y - 2}, {at.x + text.x + 3, at.y + text.y + 2},
                              IM_COL32(0, 0, 0, 190), 2);
            dl->AddText(at, IM_COL32_WHITE, e.name.c_str());
        }
        auto* c = e.get<ColliderComponent>();
        if (!c) continue;
        auto line = [&](glm::vec3 a, glm::vec3 b) {
            ImVec2 p, q;
            if (point(glm::vec3(model * glm::vec4(c->offset + a, 1)), p) &&
                point(glm::vec3(model * glm::vec4(c->offset + b, 1)), q))
                dl->AddLine(p, q, c->trigger ? IM_COL32(255,191,56,255) : IM_COL32(100,255,140,255), 1.5f);
        };
        if (c->shape == ColliderComponent::Shape::Sphere) {
            for (int plane = 0; plane < (flat ? 1 : 3); ++plane) {
                auto circle = [&](float angle) {
                    glm::vec3 v(0);
                    v[plane] = std::cos(angle) * c->radius;
                    v[(plane + 1) % 3] = std::sin(angle) * c->radius;
                    return v;
                };
                for (int i = 0; i < 32; ++i) line(circle(i * .19634954f), circle((i+1) * .19634954f));
            }
        } else {
            auto vertex = [&](int mask) {
                return .5f * c->size * glm::vec3(mask & 1 ? 1 : -1, mask & 2 ? 1 : -1, flat ? 0 : mask & 4 ? 1 : -1);
            };
            for (int i = 0; i < (flat ? 4 : 8); ++i)
                for (int bit = 1; bit <= (flat ? 2 : 4); bit *= 2)
                    if (!(i & bit)) line(vertex(i), vertex(i | bit));
        }
    }
}

void picture(Application& game, const fs::path& output, const std::string& entity, const std::string& view) {
    auto& scene = game.scene();
    const auto old = game.renderer().cameraOverride();
    uint32_t temporary = 0;
    auto target = fs::absolute(output);
    if (target.extension() != ".png") throw std::runtime_error("Output must have a .png extension");
    fs::create_directories(target.parent_path());
    const fs::path ppm = target.parent_path() / (".capture-" + std::to_string(::getpid()) + ".ppm");
    struct Restore {
        Application& game;
        uint32_t before;
        uint32_t& temporary;
        fs::path file;
        ~Restore() {
            game.renderer().setCameraOverride(before);
            if (temporary) game.scene().destroyEntity(temporary);
            std::error_code ec;
            fs::remove(file, ec);
        }
    } restore{game, old, temporary, ppm};
    if (!entity.empty() || !view.empty()) {
        Entity* found = scene.findByName(entity);
        if (!entity.empty() && !found) found = scene.findByUuid(scenejson::idFrom(entity));
        if (!entity.empty() && !found) throw std::runtime_error("Cannot frame missing entity " + entity);
        glm::vec3 lo(1e30f), hi(-1e30f);
        for (auto& e : scene.entities()) {
            if (found && found != e.get() && !e->isDescendantOf(*found)) continue;
            if (!found && !e->has<MeshRendererComponent>() && !e->has<SpriteComponent>() &&
                !e->has<SkinnedMeshRendererComponent>()) continue;
            auto min = glm::vec3(-.5f), max = glm::vec3(.5f);
            if (auto* mesh = e->get<MeshRendererComponent>(); mesh && mesh->mesh) {
                min = mesh->mesh->boundsMin();
                max = mesh->mesh->boundsMax();
            }
            if (auto* skin = e->get<SkinnedMeshRendererComponent>(); skin && skin->model) {
                min = skin->model->boundsMin();
                max = skin->model->boundsMax();
            }
            for (int i = 0; i < 8; ++i) {
                const auto p = glm::vec3(e->worldMatrix(scene.is2D) * glm::vec4(
                    i & 1 ? max.x : min.x, i & 2 ? max.y : min.y, i & 4 ? max.z : min.z, 1));
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
            }
        }
        if (lo.x > hi.x) throw std::runtime_error("No visible entities to frame");
        auto& camera = scene.createEntity("__CaptureCamera", UINT64_MAX);
        temporary = camera.id();
        auto& lens = camera.add<CameraComponent>();
        lens.primary = false;
        const auto size = game.window().framebufferExtent();
        const float aspect = float(size.width) / size.height;
        const auto center = (hi + lo) * .5f;
        const float d = std::max(1.0f, glm::length(hi - lo)) * 1.22f / std::min(1.f, aspect);
        lens.orthoSize = std::max({.5f, (hi.x - lo.x) / aspect, hi.y - lo.y}) * .8f;
        lens.farClip = std::max(500.f, d * 3);
        if (view == "side") camera.transform().rotation.y = 90;
        else if (view == "top") camera.transform().rotation.x = -90;
        else if (!view.empty() && view != "front") throw std::runtime_error("Use front, side or top for --view");
        camera.transform().position = center - camera.transform().forward() * d;
        game.renderer().setCameraOverride(temporary);
    }
    game.renderer().screenshot(ppm.string());
    game.drawFrame();
    game.renderer().waitIdle();
    convert(ppm, target);
}
} // namespace tools
