#include "TaskStorage.hpp"
#include "vke/Schema.hpp"
#include "vke/File.hpp"
#include "../serial/SceneJson.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>

namespace vke::tasks {
using namespace detail;

namespace {
int64_t now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

Json newTask(const std::string& title) {
    return {{"id", ticket()}, {"title", title}, {"timestamp", now()}, {"parts", Json::array()},
            {"files", Json::array()}, {"entities", Json::array()}, {"nonRestorable", Json::array()},
            {"undone", false}};
}

Json summary(Json task) {
    task.erase("parts");
    task.erase("base");
    return task;
}

bool isScene(const Path& file) { return file.extension() == ".scene" || file.extension() == ".prefab"; }

Json document(History& history, const std::string& file, const Json& value) {
    if (value.is_null() || value.contains("large")) return nullptr;
    auto parsed = Json::parse(history.contents(value), nullptr, false);
    if (!parsed.is_object()) return nullptr;
    if (isScene(file)) {
        std::string error;
        try {
            if (!scenejson::migrate(parsed, error)) return nullptr;
            for (auto& e : parsed["entities"]) e["id"] = scenejson::idText(scenejson::idFrom(e["id"]));
        } catch (const Json::exception&) { return nullptr; }
    }
    return parsed;
}

Json entityIndex(const Json& scene) {
    Json items = Json::object();
    if (scene.contains("entities"))
        for (const auto& entity : scene.at("entities")) items[entity.at("id").get<std::string>()] = entity;
    return items;
}

void addUnique(Json& list, const Json& item) {
    if (std::find(list.begin(), list.end(), item) == list.end()) list.push_back(item);
}

void append(History& history, Json& task, const Json& changes) {
    for (const auto& change : changes) {
        const auto file = change.at("file").get<std::string>();
        const auto& before = change.at("before");
        const auto& after = change.at("after");
        addUnique(task["files"], file);
        if (before.contains("large") || after.contains("large"))
            addUnique(task["nonRestorable"], file);
        else if (isScene(file)) {
            const Json a = entityIndex(document(history, file, before));
            const Json b = entityIndex(document(history, file, after));
            const auto protectedIds = locks(history.root, file);
            std::set<std::string> ids;
            for (const auto* entries : {&a, &b})
                for (auto it = entries->begin(); it != entries->end(); ++it) ids.insert(it.key());
            for (const auto& id : ids) {
                if (a.contains(id) && b.contains(id) && a.at(id) == b.at(id)) continue;
                const auto& entity = b.contains(id) ? b.at(id) : a.at(id);
                const auto name = entity.contains("name") && entity.at("name").is_string() ? entity.at("name") : Json(id);
                addUnique(task["entities"], {{"id", id}, {"name", name}, {"file", file},
                                             {"locked", std::find(protectedIds.begin(), protectedIds.end(), id) != protectedIds.end()}});
            }
        }
        task["parts"].push_back(change);
    }
    task["timestamp"] = now();
}

// Direct file edits belong to the current explicit task, or to the most
// recent automatic one until there has been a quiet interval.
Json checkpoint(History& h, const Json& files) {
    auto& index = h.index;
    Json changes = Json::array();
    if (index.contains("baseline")) changes = between(index["baseline"], files);
    index["baseline"] = files;
    if (changes.empty()) return Json::array();
    if (index.contains("active")) {
        append(h, index["active"], changes);
    } else {
        auto& tasks = index["tasks"];
        if (tasks.empty() || !tasks.back().value("automatic", false) || tasks.back().value("undone", false) ||
            tasks.back().value("closed", false) || now() - tasks.back().value("timestamp", int64_t{0}) > 1500) {
            auto task = newTask("External edits");
            task["automatic"] = true;
            tasks.push_back(std::move(task));
        }
        append(h, tasks.back(), changes);
    }
    Json paths = Json::array();
    for (const auto& change : changes) paths.push_back(change.at("file"));
    return paths;
}

Json scan(History& h) {
    return h.snapshot(h.root, h.index.value("baseline", Json::object()));
}

void closeGroup(History& h) {
    auto& tasks = h.index["tasks"];
    if (!tasks.empty() && tasks.back().value("automatic", false)) tasks.back()["closed"] = true;
}

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    for (size_t i = 0; i < text.size();) {
        auto end = text.find('\n', i);
        const auto next = end == std::string::npos ? text.size() : end + 1;
        out.push_back(text.substr(i, next - i));
        i = next;
    }
    return out;
}

// Scripts and docs are merged only where the line correspondence is
// unambiguous. For inserts, deletes or a binary file, preserve the later edit
// and report the overlap instead of guessing its meaning.
Json mergeLines(History& h, const Json& base, const Json& here, const Json& incoming) {
    const auto a = lines(h.contents(base)), b = lines(h.contents(here)), c = lines(h.contents(incoming));
    if (a.size() != b.size() || a.size() != c.size()) return nullptr;
    std::string changed;
    for (size_t i = 0; i < a.size(); ++i) {
        if (b[i] != a[i] && c[i] != a[i] && c[i] != b[i]) return nullptr;
        changed += b[i] == a[i] ? c[i] : b[i];
    }
    return h.remember(changed);
}

void conflict(Json& problems, const std::string& file, const char* reason) {
    problems.push_back({{"file", file}, {"reason", reason}});
}

Json combine(History& h, const Json& files, const Json& parts, bool reverse, Json& problems) {
    Json merged = files;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto& part = parts.at(reverse ? parts.size() - i - 1 : i);
        const std::string file = part.at("file");
        const auto& base = part.at(reverse ? "after" : "before");
        const auto& incoming = part.at(reverse ? "before" : "after");
        const auto local = current(merged, file);
        if (matches(local, incoming)) continue;
        if (base.contains("large") || incoming.contains("large") || local.contains("large")) {
            if (!reverse) conflict(problems, file, "File exceeds the 16 MiB history limit");
            continue;
        }
        if (!reverse && file.starts_with("art/source/")) {
            conflict(problems, file, "Original art is read-only");
            continue;
        }
        if (isScene(file)) {
            const auto protectedIds = locks(h.root, file);
            if (!protectedIds.empty()) {
                const auto a = entityIndex(document(h, file, base));
                const auto b = entityIndex(document(h, file, incoming));
                for (const auto& key : protectedIds) {
                    const std::string id = key;
                    if (current(a, id) != current(b, id))
                        problems.push_back({{"file", file}, {"id", id}, {"reason", "Entity is locked"}});
                }
            }
        }
        if (matches(base, local)) {
            update(merged, file, incoming);
            continue;
        }
        const auto extension = Path(file).extension();
        if (isScene(file) || extension == ".json") {
            const auto before = document(h, file, base), here = document(h, file, local), there = document(h, file, incoming);
            if (before.is_object() && here.is_object() && there.is_object()) {
                auto result = merge(before, here, there);
                if (result.conflicts.empty()) {
                    if (result.document != here)
                        merged[file] = h.remember(isScene(file) ? formatScene(result.document) : result.document.dump(2) + "\n");
                } else {
                    for (auto& item : result.conflicts) {
                        item["file"] = file;
                        problems.push_back(std::move(item));
                    }
                }
                continue;
            }
        } else if ((extension == ".cpp" || extension == ".hpp" || extension == ".md" ||
                    extension == ".txt" || extension == ".frag" || extension == ".vert") &&
                   !base.is_null() && !local.is_null() && !incoming.is_null()) {
            auto changed = mergeLines(h, base, local, incoming);
            if (!changed.is_null()) {
                merged[file] = std::move(changed);
                continue;
            }
        }
        conflict(problems, file, "The file also has later edits");
    }
    return merged;
}

Json rejected(const Json& problems) {
    auto result = failure("Overlapping edits. No project files were written.");
    result["conflicts"] = problems;
    return result;
}

// Large files are copied but not stored in history. A changed large file
// cannot be brought back from a copy without an undo checkpoint.
Json copySnapshot(History& history, const Path& project, const Json& task) {
    auto snapshot = history.snapshot(project);
    for (auto& [file, value] : snapshot.items()) {
        if (!value.contains("large")) continue;
        const auto original = current(task.at("base"), file);
        if (original.contains("large") && task.at("largeFiles").contains(file) &&
            task.at("largeFiles").at(file) == value)
            value = original;
    }
    return snapshot;
}

Json endCopy(const Path& project, const Path& root, const Validate& validate) {
    require(bool(validate), "To merge a copy, run check and test on the merged project first");
    const auto id = project.filename().string();
    const auto candidate = state(root) / "verify" / ticket();
    Json original, proposed;
    {
        History history(root);
        require(!history.index.contains("active"), "Finish the open task in the main project first");
        const auto& task = history.index.at("copies").at(id);
        original = scan(history);
        proposed = copySnapshot(history, project, task);
        Json problems = Json::array();
        const auto merged = combine(history, original, between(task.at("base"), proposed), false, problems);
        if (!problems.empty()) return rejected(problems);
        history.materialize(candidate, merged);
    }

    // Do not block edits in the main project while compiling and playing.
    // Recheck both snapshots and the locks before committing the result.
    const auto validation = validate(candidate);
    if (!validation.value("ok", false)) {
        auto out = failure("Check or playtests failed. The copy is still open.");
        out["validation"] = validation;
        out["candidate"] = candidate.string();
        return out;
    }
    std::error_code ec;
    remove_all(candidate, ec); // this isolated verification folder was created above

    History history(root);
    require(!history.index.contains("active"), "Finish the open task in the main project first");
    auto task = history.index.at("copies").at(id);
    auto files = scan(history);
    require(between(original, files).empty() && between(proposed, copySnapshot(history, project, task)).empty(),
            "Files changed during validation. Run task end again.");
    checkpoint(history, files);
    Json problems = Json::array();
    const auto merged = combine(history, files, between(task.at("base"), proposed), false, problems);
    if (!problems.empty()) return rejected(problems);
    auto changes = between(files, merged);
    task.erase("base");
    task.erase("largeFiles");
    append(history, task, changes);
    history.index["tasks"].push_back(task);
    history.index["copies"].erase(id);
    history.index["baseline"] = merged;
    history.publish(changes);
    return {{"ok", true}, {"id", id}, {"task", summary(task)}, {"validation", validation}};
}
} // namespace

Json begin(const Path& root, const std::string& title, bool copy) {
    return command([&] {
        require(title.find_first_not_of(" \n\t\r") != std::string::npos, "A task needs a title");
        History history(root);
        require(history.root == mainProject(root), "Finish the task in this copy before starting another");
        require(!history.index.contains("active"), "A task is already open. Run task end first.");
        auto files = scan(history);
        checkpoint(history, files);
        closeGroup(history);
        auto task = newTask(title);
        const std::string id = task["id"];
        auto project = history.root;
        if (copy) {
            project = state(history.root) / "work" / id;
            history.materialize(project, files);
            task["base"] = files;
            task["copy"] = true;
            task["project"] = project.string();
            auto& large = task["largeFiles"] = Json::object();
            const auto snapshot = history.snapshot(project);
            for (const auto& [file, entry] : snapshot.items())
                if (entry.contains("large")) large[file] = entry;
            history.index["copies"][id] = task;
        } else history.index["active"] = task;
        history.save();
        return Json{{"ok", true}, {"id", id}, {"project", project.string()}, {"copy", copy}};
    });
}

Json end(const Path& root, const Validate& validate) {
    return command([&] {
        const auto project = canonical(root), main = mainProject(root);
        if (project != main) return endCopy(project, main, validate);
        History h(project);
        require(h.index.contains("active"), "No active task. End a copied task in its own project.");
        checkpoint(h, scan(h));
        auto task = h.index["active"];
        h.index.erase("active");
        h.index["tasks"].push_back(task);
        h.save();
        return Json{{"ok", true}, {"id", task["id"]}, {"task", summary(task)}};
    });
}

Json list(const Path& root) {
    return command([&] {
        const auto& index = readJson(state(mainProject(root)) / "history/index.json");
        auto tasks = Json::array(), copies = Json::array();
        if (index.contains("tasks"))
            for (const auto& task : index.at("tasks")) tasks.push_back(summary(task));
        if (index.contains("copies"))
            for (const auto& task : index.at("copies")) {
                auto copy = summary(task);
                copy.erase("largeFiles");
                copies.push_back(std::move(copy));
            }
        return Json{{"ok", true}, {"tasks", tasks}, {"copies", copies},
                    {"active", index.contains("active") ? summary(index.at("active")) : Json(nullptr)}};
    });
}

Json undo(const Path& root, const std::string& id) {
    return command([&] {
        History history(root);
        require(!history.index.contains("active"), "End the open task before undo");
        auto& tasks = history.index["tasks"];
        auto it = std::find_if(tasks.rbegin(), tasks.rend(), [&](const Json& t) {
            return !t.value("undone", false) && (id.empty() ? !t.at("parts").empty() : t.at("id") == id);
        });
        require(it != tasks.rend(), id.empty() ? "No task to undo" : "Not an undoable task: " + id);
        // A later hand edit must not become the target of an implicit undo.
        // Close any quiet-time group and resolve the id before observing it.
        const auto target = it->at("id");
        auto files = scan(history);
        closeGroup(history);
        checkpoint(history, files);
        it = std::find_if(tasks.rbegin(), tasks.rend(), [&](const Json& t) { return t.at("id") == target; });
        Json problems = Json::array();
        const auto merged = combine(history, files, it->at("parts"), true, problems);
        if (!problems.empty()) return rejected(problems);
        auto changes = between(files, merged);
        (*it)["undone"] = true;
        auto task = summary(*it);
        history.index["baseline"] = merged;
        history.publish(changes);
        return Json{{"ok", true}, {"task", task}, {"id", task["id"]}, {"nonRestorable", task["nonRestorable"]}};
    });
}

Json observe(const Path& root) {
    return command([&] {
        History h(root);
        const auto files = scan(h);
        const bool update = !h.index.contains("baseline") || h.index.at("baseline") != files;
        auto changed = checkpoint(h, files);
        if (update) h.save();
        Json versions = Json::object();
        for (const auto& [path, entry] : files.items())
            versions[path] = entry.contains("large") ? entry.at("stamp") : entry.at("key");
        return Json{{"ok", true}, {"changed", changed}, {"versions", versions}};
    });
}

Json save(const Path& root, const Path& scene, const std::string& expected, const std::string& content) {
    return command([&] {
        History h(root);
        const auto path = safePath(h.root, scene);
        std::string bytes;
        require(readFile(path, bytes) && bytes == expected,
                scene.string() + " changed on disk. Review the latest version before saving.");
        auto files = scan(h);
        checkpoint(h, files);
        closeGroup(h);
        // Observe again after building the checkpoint. A changed file requires
        // another merge, even if its modification timestamp is unchanged.
        require(readFile(path, bytes) && bytes == expected, scene.string() + " changed during save. Try again.");
        write(path, content);
        h.index["baseline"][scene.generic_string()] = h.remember(content);
        h.save();
        return Json{{"ok", true}};
    });
}

Json acknowledge(const Path& root, const std::vector<Path>& paths) {
    return command([&] {
        History h(root);
        auto files = scan(h);
        if (!h.index.contains("baseline")) h.index["baseline"] = files;
        auto& baseline = h.index["baseline"];
        for (const auto& path : paths) {
            auto file = path.lexically_normal().generic_string();
            update(baseline, file, current(files, file));
        }
        closeGroup(h);
        h.save();
        return Json{{"ok", true}};
    });
}

} // namespace vke::tasks
