#include "vke/Art.hpp"

#include "vke/Assets.hpp"
#include "vke/File.hpp"
#include "vke/Texture.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <map>
#include <set>

namespace vke {
namespace {

using nlohmann::json;
namespace fs = std::filesystem;

// A style guide can be ordinary prose. Only literal #RRGGBB colors are rules.
// Alpha is separate, so translucent pixels on an outline need no extra entries.
std::set<unsigned> palette(const fs::path& project) {
    std::string text;
    readFile(project / "art/STYLE.md", text);
    std::set<unsigned> colors;
    for (size_t i = 0; i + 7 <= text.size(); ++i) {
        if (text[i] != '#') continue;
        const char* begin = text.data() + i + 1;
        unsigned value = 0;
        auto [end, error] = std::from_chars(begin, text.data() + text.size(), value, 16);
        if (error == std::errc{} && end == begin + 6) colors.insert(value);
    }
    return colors;
}

struct Frame {
    int left = INT_MAX, top = INT_MAX, right = -1, bottom = -1;
    int pixels = 0;
    bool moved(const Frame& other, int tolerance) const {
        if (!pixels || !other.pixels) return pixels != other.pixels;
        return std::abs(left - other.left) > tolerance || std::abs(top - other.top) > tolerance ||
               std::abs(right - other.right) > tolerance || std::abs(bottom - other.bottom) > tolerance;
    }
};

struct Grid {
    int columns = 1, rows = 1;
    bool fits(const Image& image) const {
        return columns > 0 && rows > 0 && image.width % columns == 0 && image.height % rows == 0 &&
               int64_t(columns) * rows <= 65536;
    }
    bool operator==(const Grid&) const = default;
};

struct Metrics {
    std::vector<Frame> frames;
    unsigned transparent = 0, visible = 0, offPalette = 0;
    Metrics(const Image& image, Grid grid, const std::set<unsigned>& colors) : frames(grid.columns * grid.rows) {
        const int width = int(image.width) / grid.columns, height = int(image.height) / grid.rows;
        auto* p = image.rgba.data();
        for (int y = 0; y < int(image.height); ++y)
            for (int x = 0; x < int(image.width); ++x, p += 4) {
                if (p[3] < 255) ++transparent;
                if (p[3] < 16) continue;
                ++visible;
                if (!colors.empty() && !colors.contains((p[0] << 16) | (p[1] << 8) | p[2])) ++offPalette;
                Frame& f = frames[(y / height) * grid.columns + x / width];
                f.left = std::min(f.left, x);
                f.right = std::max(f.right, x);
                f.top = std::min(f.top, y);
                f.bottom = std::max(f.bottom, y);
                ++f.pixels;
            }
    }
};

std::map<std::string, Grid> sheets(const fs::path& project) {
    std::map<std::string, Grid> grids;
    for (auto kind : {AssetKind::Scene, AssetKind::Prefab}) {
        for (const auto& file : listAssets(project, kind)) {
            std::string text;
            if (!readFile(project / file, text)) continue;
            const auto document = json::parse(text, nullptr, false);
            if (!document.contains("entities")) continue; // vke check reports malformed scenes
            for (const auto& entity : document["entities"]) {
                if (!entity.contains("sprite") || !entity.contains("animation")) continue;
                const auto& sprite = entity["sprite"];
                const auto& anim = entity["animation"];
                if (!sprite.contains("texture") || !sprite["texture"].is_string() || !anim.is_object()) continue;
                auto number = [&](const char* field) {
                    if (!anim.contains(field)) return 1;
                    return anim[field].is_number_integer() ? anim[field].get<int>() : 0;
                };
                const auto path = fs::path(sprite["texture"].get<std::string>()).lexically_normal().generic_string();
                const Grid grid{number("columns"), number("rows")};
                auto [it, added] = grids.emplace(path, grid);
                if (!added && grid != it->second) it->second = {0, 0}; // two incompatible uses
            }
        }
    }
    return grids;
}

} // namespace

nlohmann::json checkArt(const std::filesystem::path& project) {
    json results = json::array(), diagnostics = json::array();
    bool ok = true;
    auto report = [&](const std::string& path, const char* code, std::string reason, const char* remedy, bool error = true) {
        diagnostics.push_back({{"severity", error ? "error" : "warning"}, {"file", path}, {"code", code},
                               {"message", std::move(reason)}, {"suggestion", remedy}});
        if (error) ok = false;
    };

    const auto colors = palette(project);
    const auto grids = sheets(project);
    const fs::path originals = "art/source";
    for (const auto& file : listAssets(project, AssetKind::Image)) {
        const fs::path name = fs::path(file).lexically_relative(originals);
        if (name.empty() || *name.begin() == "..") continue;
        fs::path out = "assets" / name;
        std::error_code ec;
        if (!fs::exists(project / out, ec)) {
            auto png = out;
            png.replace_extension(".png");
            if (fs::exists(project / png, ec)) out = png;
        }
        const std::string asset = out.generic_string();
        const auto before = loadImage((project / file).string());
        const auto after = loadImage((project / out).string());
        const Grid grid = grids.contains(asset) ? grids.at(asset) : Grid{};
        json& picture = results.emplace_back(json{{"source", file}, {"asset", asset},
            {"size", {before.width, before.height}}, {"resultSize", {after.width, after.height}},
            {"grid", {grid.columns, grid.rows}}, {"ok", false}});

        if (before.rgba.empty()) {
            report(file, "art-source", "Cannot read original", "Check the image format.");
            continue;
        }
        if (after.rgba.empty()) {
            report(asset, "art-output", "Missing or unreadable redraw of " + file,
                   "Place a matching file under assets/. The extension can also be .png.");
            continue;
        }
        if (before.width != after.width || before.height != after.height) {
            report(asset, "art-size", "The redraw changed the image size",
                   "Keep the original canvas and its padding.");
            continue;
        }
        if (!grid.fits(before)) {
            report(asset, "art-grid", "Conflicting or invalid frame grid",
                   "Use the same columns and rows everywhere and divide the sheet evenly.");
            continue;
        }
        const size_t count = diagnostics.size();
        const Metrics a(before, grid, {}), b(after, grid, colors);
        picture["visiblePixels"] = {a.visible, b.visible};
        picture["transparentPixels"] = {a.transparent, b.transparent};
        picture["offPalette"] = b.offPalette;
        if ((a.transparent == 0) != (b.transparent == 0))
            report(asset, "art-alpha", "The redraw added or lost transparency", "Preserve the alpha channel.");
        const int tolerance = int(std::min(before.width / grid.columns, before.height / grid.rows) / 16);
        json moved = json::array();
        for (size_t i = 0; i < a.frames.size(); ++i)
            if (a.frames[i].moved(b.frames[i], tolerance)) moved.push_back(i);
        picture["movedFrames"] = moved;
        if (!moved.empty())
            report(asset, "art-bounds", "The outline moved in frame " + std::to_string(moved.front().get<size_t>()),
                   "Keep the same content bounds and row-major frame order.");
        if (b.offPalette)
            report(asset, "art-palette", std::to_string(b.offPalette) + " visible pixels outside the palette",
                   "Use the #RRGGBB colors in art/STYLE.md.");
        picture["ok"] = diagnostics.size() == count;
    }
    if (results.empty())
        report("art/source", "art-empty", "No original pictures found", "Put originals in art/source/ and redraws in assets/.");
    else if (colors.empty())
        report("art/STYLE.md", "art-style", "No reference palette found", "List approved colors as #RRGGBB.", false);
    return {{"ok", ok}, {"paletteSize", colors.size()}, {"pictures", std::move(results)}, {"diagnostics", std::move(diagnostics)}};
}

} // namespace vke
