#include "Console.hpp"

#include <regex>
#include <sstream>

namespace fs = std::filesystem;

void Console::add(std::string text, Level level) {
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) lines_.push_back({line, level, {}, 0});
    while (lines_.size() > 1000) lines_.pop_front();
}

int Console::addCompilerOutput(const std::string& output, const fs::path& project) {
    static const std::regex diagnostic(R"(^(.+?):(\d+):(?:(\d+):)? (fatal error|error|warning|note): (.*)$)");
    int errors = 0;
    std::istringstream in(output);
    for (std::string text; std::getline(in, text);) {
        std::smatch match;
        if (std::regex_match(text, match, diagnostic)) {
            Line line;
            line.file = match[1].str();
            line.line = std::stoi(match[2]);
            const std::string kind = match[4];
            const bool isError = kind != "warning" && kind != "note";
            line.level = isError ? Level::Error : kind == "warning" ? Level::Warning : Level::Detail;
            errors += isError;
            // Engine headers keep their full path, scripts show a short one.
            const fs::path rel = line.file.lexically_relative(project);
            const bool inside = !rel.empty() && rel.begin()->string() != "..";
            line.text = (inside ? rel : line.file).generic_string() + ":" + match[2].str() + ": " + kind + ": " + match[5].str();
            lines_.push_back(std::move(line));
        } else if (text.find_first_not_of(' ') != std::string::npos && text[text.find_first_not_of(' ')] == '|') {
            // Carets below the source line only make sense in a fixed-width font.
        } else if (!text.empty())
            // Source excerpts and "In member function ..." lines.
            lines_.push_back({text, text.find("undefined reference") != std::string::npos ? Level::Error : Level::Detail, {}, 0});
    }
    while (lines_.size() > 1000) lines_.pop_front();
    return errors;
}
