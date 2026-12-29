#include "ExternalEditor.hpp"

#include <cstdlib>
#include <sstream>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {
std::string shellQuoted(const std::string& text) {
    std::string out = "'";
    for (char c : text) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

bool installed(const std::string& program) {
    const char* path = std::getenv("PATH");
    std::istringstream dirs(path ? path : "");
    for (std::string dir; std::getline(dirs, dir, ':');)
        if (::access((fs::path(dir) / program).c_str(), X_OK) == 0) return true;
    return false;
}

void replace(std::string& text, const std::string& from, const std::string& to) {
    for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
}
} // namespace

std::string editorCommand(const fs::path& file, int line) {
    std::string command;
    if (const char* chosen = std::getenv("VKE_SCRIPT_EDITOR"); chosen && *chosen)
        command = chosen;
    else if (line > 0)
        for (const char* known : {"code -g {file}:{line}", "codium -g {file}:{line}", "zed {file}:{line}", "subl {file}:{line}",
                                  "kate --line {line} {file}", "gnome-text-editor +{line} {file}", "gedit +{line} {file}"})
            if (const std::string text = known; installed(text.substr(0, text.find(' ')))) {
                command = text;
                break;
            }
    if (command.empty()) command = "xdg-open {file}";
    if (command.find("{file}") == std::string::npos) command += " {file}";
    replace(command, "{line}", std::to_string(line > 0 ? line : 1));
    replace(command, "{file}", shellQuoted(file.string()));
    return command;
}

void openInEditor(const fs::path& file, int line) {
    [[maybe_unused]] const int status = std::system((editorCommand(file, line) + " >/dev/null 2>&1 &").c_str());
}
