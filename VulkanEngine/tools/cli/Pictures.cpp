#include "Pictures.hpp"

#include "SceneJson.hpp"
#include <vke/Application.hpp>
#include <vke/File.hpp>
#include <imgui.h>
#include <png.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <unistd.h>

namespace tools {
namespace fs = std::filesystem;
using namespace vke;
using nlohmann::json;

namespace {
struct Picture {
    int width = 0, height = 0;
    std::vector<unsigned char> rgb;
    unsigned at(int i) const { return rgb[i * 3] << 16 | rgb[i * 3 + 1] << 8 | rgb[i * 3 + 2]; }
};

Picture read(const fs::path& ppm) {
    std::ifstream input(ppm, std::ios::binary);
    std::string kind;
    Picture p;
    int range;
    if (!(input >> kind >> p.width >> p.height >> range) || kind != "P6" || p.width < 1 || p.height < 1 ||
        p.width > 16384 || p.height > 16384 || range != 255 || input.get() != '\n')
        throw std::runtime_error("Renderer did not produce an RGB frame");
    p.rgb.resize(size_t(p.width) * p.height * 3);
    if (!input.read(reinterpret_cast<char*>(p.rgb.data()), p.rgb.size()))
        throw std::runtime_error("Incomplete RGB frame");
    return p;
}

void write(const Picture& picture, const fs::path& path) {
    png_image png{};
    png.version = PNG_IMAGE_VERSION;
    png.width = picture.width;
    png.height = picture.height;
    png.format = PNG_FORMAT_RGB;
    png_alloc_size_t size = 0;
    if (!png_image_write_to_memory(&png, nullptr, &size, 0, picture.rgb.data(), 0, nullptr))
        throw std::runtime_error(png.message);
    std::string bytes(size, '\0'), error;
    if (!png_image_write_to_memory(&png, bytes.data(), &size, 0, picture.rgb.data(), 0, nullptr))
        throw std::runtime_error(png.message);
    bytes.resize(size);
    if (!writeFileAtomic(path, bytes, error)) throw std::runtime_error(error);
}

// White text on black, straight into the pixels.
struct Label {
    int x, y, width = 6, height = 18;
    std::string text;
    Label(const std::string& text, int cx, int cy) : text(text) {
        for (unsigned char c : text) width += int(std::ceil(font().GetCharAdvance(c) * size()));
        x = cx - width / 2, y = cy - height / 2;
    }
    static ImFont& font() { return *ImGui::GetIO().Fonts->Fonts.back(); }
    static float size() { return 14 / font().FontSize; }
    void draw(Picture& p) const {
        unsigned char* atlas;
        int w, h;
        ImGui::GetIO().Fonts->GetTexDataAsAlpha8(&atlas, &w, &h);
        auto put = [&](int px, int py, int value) {
            if (px < 0 || py < 0 || px >= p.width || py >= p.height) return;
            std::fill_n(&p.rgb[(size_t(py) * p.width + px) * 3], 3, static_cast<unsigned char>(value));
        };
        for (int i = 0; i < height; ++i)
            for (int k = 0; k < width; ++k) put(x + k, y + i, 0);
        float pen = x + 3;
        for (unsigned char c : text) {
            const ImFontGlyph* g = font().FindGlyph(c);
            for (int py = 0; py < height; ++py)
                for (int px = int(pen); px <= int(pen + g->X1 * size()); ++px) {
                    float sum = 0;
                    for (int s = 0; s < 9; ++s) {
                        const float u = ((px + (s % 3 + .5f) / 3 - pen) / size() - g->X0) / (g->X1 - g->X0);
                        const float v = ((py - 2 + (s / 3 + .5f) / 3) / size() - g->Y0) / (g->Y1 - g->Y0);
                        if (u < 0 || u >= 1 || v < 0 || v >= 1) continue;
                        sum += atlas[int((g->V0 + (g->V1 - g->V0) * v) * h) * w + int((g->U0 + (g->U1 - g->U0) * u) * w)];
                    }
                    if (sum > 0) put(px, y + py, int(sum / 9));
                }
            pen += g->AdvanceX * size();
        }
    }
};

// Gives every drawn entity a flat color of its own until it is destroyed.
class Colors {
public:
    explicit Colors(Application& game) : game_(game), clear_(game.renderer().clearColor), post_(game.renderer().postProcessEnabled()) {
        auto& r = game.renderer();
        const auto names = r.shaderNames();
        if (std::find(names.begin(), names.end(), "__flat") == names.end()) {
            r.registerShader("__flat", "shaders/basic.vert.spv", "shaders/flat.frag.spv");
            r.registerSkinnedShader("__flat", "shaders/skinned.vert.spv", "shaders/flat.frag.spv");
        }
        r.clearColor = {0, 0, 0, 1};
        r.setPostProcessEnabled(false);
        auto change = [&](Entity& e, auto& value, auto&& to) {
            undo_.push_back([&value, old = value] { value = old; });
            to(value, color(e));
        };
        auto material = [](Material& m, const glm::vec4& c) { m = {}, m.albedo = c, m.shader = "__flat"; };
        game.scene().forEach<Transform>([&](Entity& e, Transform&) {
            if (auto* mr = e.get<MeshRendererComponent>(); mr && mr->mesh) change(e, mr->material, material);
            if (auto* smr = e.get<SkinnedMeshRendererComponent>(); smr && smr->model) change(e, smr->material, material);
            if (auto* sprite = e.get<SpriteComponent>())
                change(e, *sprite, [](SpriteComponent& s, const glm::vec4& c) { s.color = c, s.texture = nullptr; });
            if (auto* map = e.get<TilemapComponent>())
                change(e, map->legend, [](auto& legend, const glm::vec4& c) { for (auto& [_, tile] : legend) tile.color = c; });
            if (auto* effect = e.get<ParticleEmitterComponent>()) change(e, effect->particles, [](auto& p, const glm::vec4&) { p.clear(); });
        });
    }
    ~Colors() {
        for (auto it = undo_.rbegin(); it != undo_.rend(); ++it) (*it)();
        game_.renderer().clearColor = clear_;
        game_.renderer().setPostProcessEnabled(post_);
    }
    Colors(const Colors&) = delete;

    // Lists what the picture shows, largest first, and writes the names on it.
    json describe(Picture& p) const {
        struct Seen { int count = 0, x0 = INT_MAX, y0 = INT_MAX, x1 = -1, y1 = -1; double x = 0, y = 0; };
        std::map<unsigned, Seen> seen;
        for (int i = 0; i < p.width * p.height; ++i) {
            const int x = i % p.width, y = i / p.width;
            Seen& s = seen[p.at(i)];
            ++s.count, s.x += x, s.y += y;
            s.x0 = std::min(s.x0, x), s.x1 = std::max(s.x1, x), s.y0 = std::min(s.y0, y), s.y1 = std::max(s.y1, y);
        }
        json list = json::array(), hidden = json::array();
        std::vector<std::pair<const Entity*, unsigned>> found;
        for (const auto& [color, e] : entities_) {
            if (seen.contains(color)) found.emplace_back(e, color);
            else hidden.push_back(e->name);
        }
        std::stable_sort(found.begin(), found.end(), [&](const auto& a, const auto& b) { return seen[a.second].count > seen[b.second].count; });
        std::vector<Label> labels;
        for (const auto& [e, color] : found) {
            const Seen& s = seen[color];
            char hex[8];
            std::snprintf(hex, sizeof hex, "#%06x", color);
            list.push_back({{"id", scenejson::idText(e->uuid())}, {"name", e->name}, {"color", hex}, {"pixels", s.count},
                            {"box", {s.x0, s.y0, s.x1, s.y1}}});
            if (s.count < 30 || labels.size() >= 60) continue;
            // On its own pixel closest to its middle.
            int best = 0;
            double nearest = 1e18;
            for (int i = 0; i < p.width * p.height; ++i) {
                const double dx = i % p.width - s.x / s.count, dy = i / p.width - s.y / s.count;
                if (p.at(i) == color && dx * dx + dy * dy < nearest) nearest = dx * dx + dy * dy, best = i;
            }
            Label label(e->name, best % p.width, best / p.width);
            // Above things that it would hide.
            if (s.x1 - s.x0 < label.width + 8 || s.y1 - s.y0 < label.height + 8) label.y = std::max(0, s.y0 - label.height - 2);
            if (std::none_of(labels.begin(), labels.end(), [&](const Label& l) {
                    return label.x < l.x + l.width && l.x < label.x + label.width && label.y < l.y + l.height && l.y < label.y + label.height;
                })) labels.push_back(label);
        }
        for (const Label& label : labels) label.draw(p);
        return {{"entities", list}, {"hidden", hidden}};
    }

private:
    glm::vec4 color(const Entity& e) {
        for (const auto& [value, known] : entities_)
            if (known == &e) return rgb(value);
        // Hues far apart, in a few shades. Never the background.
        unsigned value = 0;
        do {
            const float hue = std::fmod(next_ * .61803399f, 1.f) * 6, strong = next_ % 2 ? .6f : 1, bright = 1 - .25f * (next_ / 2 % 3);
            glm::vec3 c = glm::clamp(glm::vec3(std::abs(hue - 3) - 1, 2 - std::abs(hue - 2), 2 - std::abs(hue - 4)), 0.f, 1.f);
            c = glm::mix(glm::vec3(1), c, strong) * bright * 255.f;
            value = unsigned(c.r) << 16 | unsigned(c.g) << 8 | unsigned(c.b);
            ++next_;
        } while (entities_.contains(value));
        entities_[value] = &e;
        return rgb(value);
    }
    static glm::vec4 rgb(unsigned v) { return {(v >> 16) / 255.f, (v >> 8 & 255) / 255.f, (v & 255) / 255.f, 1}; }

    Application& game_;
    glm::vec4 clear_;
    bool post_;
    int next_ = 0;
    std::map<unsigned, const Entity*> entities_;
    std::vector<std::function<void()>> undo_;
};

struct Box {
    glm::vec3 lo{1e30f}, hi{-1e30f};
    void add(const Box& b) { lo = glm::min(lo, b.lo), hi = glm::max(hi, b.hi); }
};

// Bounds of an entity's own mesh or sprite in the world.
bool boundsOf(const Entity& e, bool flat, Box& out) {
    auto min = glm::vec3(-.5f), max = glm::vec3(.5f);
    if (auto* mesh = e.get<MeshRendererComponent>(); mesh && mesh->mesh) min = mesh->mesh->boundsMin(), max = mesh->mesh->boundsMax();
    else if (auto* skin = e.get<SkinnedMeshRendererComponent>(); skin && skin->model) min = skin->model->boundsMin(), max = skin->model->boundsMax();
    else if (!e.has<SpriteComponent>()) return false;
    const glm::mat4 world = e.worldMatrix(flat);
    if (std::abs(glm::determinant(glm::mat3(world))) < 1e-9f) return false; // hidden by a scale of zero
    out = {};
    for (int i = 0; i < 8; ++i) {
        const auto p = glm::vec3(world * glm::vec4(i & 1 ? max.x : min.x, i & 2 ? max.y : min.y, i & 4 ? max.z : min.z, 1));
        out.add({p, p});
    }
    return true;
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
        if (e.name.starts_with("__") || e.has<CameraComponent>() || !e.active()) continue;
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
        for (const auto& [a, b] : Physics::outline(game.scene(), e)) {
            ImVec2 p, q;
            if (point(a, p) && point(b, q))
                dl->AddLine(p, q, c->trigger ? IM_COL32(255,191,56,255) : IM_COL32(100,255,140,255), 1.5f);
        }
    }
}

json picture(Application& game, const fs::path& output, const Shot& shot) {
    auto& scene = game.scene();
    auto& renderer = game.renderer();
    const auto old = renderer.cameraOverride();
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
    json info = json::object();
    const auto& [entity, view, cut, ids, pose] = shot;
    if (!pose.is_null()) {
        auto point = [&](const char* key) {
            const auto& p = pose.at(key);
            return glm::dvec3(p.at(0).get<double>(), p.at(1).get<double>(), p.at(2).get<double>());
        };
        const auto eye = point("from"), d = point("to") - eye;
        const auto* original = scene.primaryCamera();
        auto& camera = scene.createEntity("__CaptureCamera", UINT64_MAX);
        temporary = camera.id();
        auto& lens = camera.add<CameraComponent>();
        if (original) lens = *original->get<CameraComponent>();
        lens.primary = false;
        lens.fov = pose.value("fov", lens.fov);
        const double horizontal = std::hypot(d.x, d.z);
        camera.transform().position = glm::vec3(eye);
        camera.transform().rotation = glm::degrees(glm::vec3(std::atan2(d.y, horizontal),
                                                              horizontal ? std::atan2(-d.x, -d.z) : 0., 0.));
        renderer.setCameraOverride(temporary);
        info = pose;
        info["fov"] = lens.fov;
        info["near"] = lens.nearClip;
        info["far"] = lens.farClip;
        info["reversedDepth"] = lens.reversedDepth;
    } else if (!entity.empty() || !view.empty()) {
        Entity* found = scene.findByName(entity);
        if (!entity.empty() && !found) found = scene.findByUuid(scenejson::idFrom(entity));
        if (!entity.empty() && !found) throw std::runtime_error("Cannot frame missing entity " + entity);
        if (found && !found->active()) throw std::runtime_error(entity + " is switched off, so there is nothing to see");
        Box all;
        std::vector<Box> boxes;
        for (auto& e : scene.entities()) {
            Box box;
            if (!e->active() || !boundsOf(*e, scene.is2D, box)) continue;
            if (!found || found == e.get() || e->isDescendantOf(*found)) boxes.push_back(box), all.add(box);
        }
        if (boxes.empty() && found) all.lo = found->worldPosition() - .5f, all.hi = all.lo + 1.f;
        else if (boxes.empty()) throw std::runtime_error("No visible entities to frame");
        const Entity* player = scene.primaryCamera();
        const glm::vec3 center = (all.hi + all.lo) * .5f, size = all.hi - all.lo;
        const glm::vec3 eye = player ? player->worldPosition() : center;
        const auto pixels = game.window().framebufferExtent();
        const float aspect = float(pixels.width) / pixels.height;
        auto& camera = scene.createEntity("__CaptureCamera", UINT64_MAX);
        temporary = camera.id();
        auto& lens = camera.add<CameraComponent>();
        lens.primary = false;
        lens.orthoSize = std::max({.5f, size.x / aspect, size.y}) * .8f;
        if (view == "side") camera.transform().rotation.y = 90;
        else if (view == "top") camera.transform().rotation.x = -90;
        else if (!view.empty() && view != "front") throw std::runtime_error("Use front, side or top for --view");
        const int depth = view == "side" ? 0 : view == "top" ? 1 : 2; // the axis it looks along, towards minus
        float distance = std::max(1.0f, glm::length(size)) * 1.22f / std::min(1.f, aspect);
        float open = all.hi[depth] + 1;
        if (view.empty() || scene.is2D) {
            if (cut.is_null()) open = all.hi[depth] + .05f * glm::length(size);
        } else {
            // From very far through a very long lens, which leaves sizes alone.
            const int across = depth == 0 ? 2 : 0, up = depth == 1 ? 2 : 1;
            const float tall = std::max({size[up], size[across] / aspect, .5f}) * 1.1f;
            distance = 40 * std::max(tall, size[depth]);
            lens.fov = glm::degrees(2 * std::atan(tall * .5f / distance));
            info["unitsPerPixel"] = tall / pixels.height;
            info["center"] = {center.x, center.y, center.z};
            info["right"] = depth == 0 ? "-z" : "+x";
            info["up"] = depth == 1 ? "-z" : "+y";
            if (cut.is_null() && found) open = all.hi[depth] + .01f;
            else if (cut.is_null()) {
                // Take away the wall between here and the player, with walls of
                // other rooms next to it. From above, take away all ceilings.
                for (const bool others : {false, true})
                    for (const Box& b : boxes) {
                        const glm::vec3 part = b.hi - b.lo;
                        const bool slab = std::min(part[up], part[across]) > std::max(1.f, 2 * part[depth]);
                        const bool before = eye[up] > b.lo[up] && eye[up] < b.hi[up] && eye[across] > b.lo[across] && eye[across] < b.hi[across];
                        if (slab && b.lo[depth] > eye[depth] && (before || depth == 1 || (others && b.lo[depth] > open - 1)))
                            open = std::min(open, b.lo[depth] - .01f);
                    }
            }
        }
        if (cut.is_number()) open = cut.get<float>();
        camera.transform().position = center - camera.transform().forward() * distance;
        const float near = camera.transform().position[depth] - open;
        if (open < all.hi[depth]) info["cut"] = {{"axis", std::string(1, "xyz"[depth])}, {"at", open}};
        if (near < .01f || open <= all.lo[depth]) throw std::runtime_error("Nothing is left at that --cut");
        lens.nearClip = cut.is_boolean() ? std::max(.1f, camera.transform().position[depth] - all.hi[depth] - 1000) : near;
        lens.farClip = std::max(near + 1, distance + size[depth] + 500);
        renderer.setCameraOverride(temporary);
    }
    renderer.screenshot(ppm.string());
    if (ids) {
        const Colors colors(game);
        if (renderer.beginFrame()) { // without any interface
            renderer.renderScene(scene);
            renderer.endFrame();
        }
        renderer.waitIdle();
        Picture result = read(ppm);
        info.update(colors.describe(result));
        write(result, target);
    } else {
        game.drawFrame();
        renderer.waitIdle();
        write(read(ppm), target);
    }
    return info;
}
} // namespace tools
