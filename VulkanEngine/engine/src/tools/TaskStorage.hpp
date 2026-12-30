#pragma once

// Private helpers shared by editor state, checkpoints and task operations.
#include "vke/Tasks.hpp"

namespace vke::tasks::detail {
using namespace std::filesystem;
using json = Json;

void require(bool condition, const std::string& message);
Json failure(const std::string& message);
template<class F> Json command(F&& run) {
    try { return run(); }
    catch (const std::exception& e) { return failure(e.what()); }
}

Json readJson(const Path& file, Json fallback = Json::object());
void write(const Path& file, std::string_view bytes);
void store(const Path& file, const Json& value);
bool tracked(const Path& relative);
Path safePath(const Path& project, const Path& relative);
Path state(const Path& root);
Path mainProject(const Path& root);
std::string ticket();

struct Guard {
    explicit Guard(const Path& project);
    ~Guard();
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    int fd = -1;
};

// Replacements are atomic per file. A journal completes an interrupted undo
// or copy merge before the next history operation.
struct History {
    explicit History(const Path& project);
    Path root, dir;
    Guard guard;
    Json index;
    Json snapshot(const Path& project, const Json& cache = Json::object());
    Json entry(const Path& relative);
    Json remember(std::string_view data);
    std::string contents(const Json& entry);
    void materialize(const Path& destination, const Json& snapshot);
    void publish(const Json& changes);
    void save();
private:
    void finish(const Json& journal);
};

Json between(const Json& before, const Json& after);
bool matches(const Json& left, const Json& right);
Json current(const Json& files, const std::string& file);
void update(Json& files, const std::string& file, const Json& entry);

Json activity(const Path& root);
Json live(const Path& root);

} // namespace vke::tasks::detail
