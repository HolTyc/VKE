#pragma once

#include <vke/File.hpp>

#include <filesystem>
#include <string>
#include <vector>

// Unsaved scenes are mirrored to <project>/.vke/recovery/ while they are being
// edited. The copy is deleted on save or discard, so finding one when a scene
// opens means the last session ended without either.
namespace recovery {
namespace fs = std::filesystem;

inline fs::path folder(const fs::path& project) {
    return project / ".vke" / "recovery";
}

// One file per scene. '/' cannot appear in a file name, so escape it.
inline fs::path fileFor(const fs::path& project, const fs::path& scene) {
    std::string name;
    for (char c : scene.lexically_normal().generic_string()) {
        if (c == '%') name += "%25";
        else if (c == '/') name += "%2F";
        else name += c;
    }
    return folder(project) / name;
}

inline fs::path sceneFor(const fs::path& file) {
    const std::string name = file.filename().string();
    std::string path;
    for (size_t i = 0; i < name.size(); ++i) {
        const bool escaped = name[i] == '%' && i + 2 < name.size();
        path += !escaped ? name[i] : name.compare(i, 3, "%2F") == 0 ? '/' : '%';
        if (escaped) i += 2;
    }
    return path;
}

inline bool write(const fs::path& project, const fs::path& scene, const std::string& json,
                  std::string& error) {
    std::error_code ec;
    fs::create_directories(folder(project), ec);
    return vke::writeFileAtomic(fileFor(project, scene), json, error);
}

inline void clear(const fs::path& project, const fs::path& scene) {
    std::error_code ec;
    fs::remove(fileFor(project, scene), ec);
}

inline bool read(const fs::path& project, const fs::path& scene, std::string& json) {
    return vke::readFile(fileFor(project, scene), json);
}

// Scenes with unsaved changes from an earlier session.
inline std::vector<fs::path> scenes(const fs::path& project) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder(project), ec))
        if (entry.path().extension() != ".tmp") out.push_back(sceneFor(entry.path()));
    return out;
}
} // namespace recovery
