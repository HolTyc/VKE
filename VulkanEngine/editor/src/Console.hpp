#pragma once

#include <deque>
#include <filesystem>
#include <string>

// The editor's messages. Compiler output is split into lines that know the
// file and line they are about, so a click can open them.
class Console {
public:
    enum class Level { Info, Detail, Warning, Error };
    struct Line {
        std::string text;
        Level level = Level::Info;
        std::filesystem::path file; // absolute, empty = not about a file
        int line = 0;
    };

    void add(std::string text, Level level = Level::Info);
    // Adds g++ output with paths relative to the project. Returns the number
    // of errors.
    int addCompilerOutput(const std::string& output, const std::filesystem::path& project);
    void clear() { lines_.clear(); }
    const std::deque<Line>& lines() const { return lines_; }

private:
    std::deque<Line> lines_;
};
