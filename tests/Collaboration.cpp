#include "Check.hpp"
#include <vke/Tasks.hpp>
#include <vke/File.hpp>
#include <vke/Schema.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace vke::tasks;

namespace {
const std::string scene = "scenes/main.scene", script = "scripts/Move.cpp", prefab = "prefabs/Coin.prefab";
const std::string player = "0000000000000011", wall = "0000000000000022";
const auto initial = Json::parse(R"({"version":2,"entities":[
    {"id":"0000000000000011","name":"Player","transform":{"position":[0,1,2]},
     "scripts":[{"type":"Move","props":{"speed":5,"jump":8}}]},
    {"id":"0000000000000022","name":"Wall","transform":{"position":[3,4,5]}}]})");

void put(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::string message;
    if (!vke::writeFileAtomic(file, text, message)) throw std::runtime_error(message);
}
std::string read(const fs::path& file) {
    std::string bytes;
    if (!vke::readFile(file, bytes)) throw std::runtime_error("Cannot read " + file.string());
    return bytes;
}
void project(const fs::path& root) {
    put(root / "project.json", R"({"name":"example","dimension":"2D","mainScene":"scenes/main.scene"})");
    put(root / scene, initial.dump());
    put(root / script, "int speed = 5;\nint color = 0;\n");
    put(root / prefab, R"({"version":2,"entities":[{"id":"0000000000000099","name":"Gold"}]})");
}
Json ok(Json result) {
    if (!result.value("ok", false)) throw std::runtime_error(result.dump());
    return result;
}

void randomized() {
    // Change two independently sampled entity axes. A single shared axis
    // should give exactly one precise conflict, all other edits commute.
    std::mt19937 engine(177);
    for (int i = 0; i < 5000; ++i) {
        auto local = initial, remote = initial;
        const auto a = engine() % 6, b = engine() % 6;
        auto at = [](Json& j, size_t index) -> Json& {
            return j["entities"][index / 3]["transform"]["position"][index % 3];
        };
        at(local, a) = 100 + i;
        at(remote, b) = -100 - i;
        auto result = merge(initial, local, remote);
        check(result.conflicts.size() == (a == b ? 1u : 0u), "Only overlapping axes conflict");
        check(at(result.document, a) == at(local, a) &&
              (a == b || at(result.document, b) == at(remote, b)), "Both independent edits survive");
        if (a == b) {
            check(result.conflicts[0]["id"] == initial["entities"][a / 3]["id"], "Specific entity on conflict");
            check(result.conflicts[0]["path"] == "/transform/position/" + std::to_string(a % 3), "Specific axis");
        } else check(merge(initial, remote, local).document == result.document, "Disjoint edits commute");
    }
    auto local = initial, remote = initial;
    local["entities"][0]["scripts"][0]["props"]["speed"] = 7;
    remote["entities"][0]["scripts"][0]["props"]["jump"] = 100;
    std::swap(remote["entities"][0], remote["entities"][1]);
    auto result = merge(initial, local, remote);
    const auto& props = result.document["entities"][1]["scripts"][0]["props"];
    check(props["speed"] == 7 && props["jump"] == 100 && result.conflicts.empty(),
          "Reordering entities does not cross-wire script edits");
    remote["entities"].erase(1);
    result = merge(initial, local, remote);
    check(result.conflicts.size() == 1 && result.document["entities"].size() == 2, "Keep a modified entity on delete");
    result = merge(initial, initial, remote, Json::array({player}));
    check(result.conflicts.size() == 1 && result.document["entities"].size() == 2, "A lock stops a direct delete");
    Json base{{"a", 1}, {"b", nullptr}}, mine{{"a", 1}}, other{{"a", nullptr}, {"b", nullptr}};
    check(merge(base, mine, other).document == Json{{"a", nullptr}}, "Null and absent are distinct");
}

void history(const fs::path& root) {
    project(root);
    ok(observe(root));
    auto opened = ok(begin(root, "Change a scene, prefab and script"));
    check(!begin(root, "Nested task")["ok"].get<bool>(), "No overlapping ordinary tasks");
    auto agent = initial;
    agent["entities"][0]["name"] = "Runner";
    put(root / scene, agent.dump());
    put(root / script, "int speed = 8;\nint color = 0;\n");
    const auto oldPrefab = read(root / prefab);
    put(root / prefab, R"({"version":2,"entities":[{"id":"0000000000000099","name":"Silver"}]})");
    const auto task = ok(end(root))["task"];
    check(task["id"] == opened["id"] && task["files"].size() == 3 && task["entities"].size() == 2,
          "Activity names changed files and entities");
    auto person = agent;
    person["entities"][1]["name"] = "Blue wall";
    check(!save(root, scene, initial.dump(), person.dump())["ok"].get<bool>() && read(root / scene) == agent.dump(),
          "An out-of-date editor cannot overwrite the disk");
    ok(save(root, scene, agent.dump(), person.dump()));
    put(root / script, "int speed = 8;\nint color = 9;\n");
    ok(undo(root, task["id"]));
    person["entities"][0]["name"] = "Player";
    check(Json::parse(read(root / scene)) == person, "Undo keeps later manual edits in the same scene");
    check(read(root / script) == "int speed = 5;\nint color = 9;\n", "Disjoint lines survive");
    check(read(root / prefab) == oldPrefab, "Prefab restored byte for byte");

    ok(begin(root, "Conflicting changes"));
    put(root / scene, agent.dump());
    put(root / script, "new\n");
    const auto latest = ok(end(root));
    auto overlap = agent;
    overlap["entities"][0]["name"] = "Later";
    put(root / scene, overlap.dump());
    const auto conflict = undo(root, latest["id"]);
    check(!conflict["ok"].get<bool>() && conflict["conflicts"][0]["id"] == player, "Report the overlap");
    check(read(root / scene) == overlap.dump() && read(root / script) == "new\n",
          "A conflict aborts the entire change");
}

void watcher(const fs::path& root) {
    project(root);
    ok(observe(root));
    const auto file = root / "assets/raw.bin";
    put(file, std::string("abc\0\xff", 5));
    ok(observe(root));
    put(file, std::string("def\0\xff", 5));
    fs::remove(root / prefab);
    ok(observe(root));
    check(ok(list(root))["tasks"].size() == 1, "Group direct edits while files are changing");
    ok(undo(root));
    check(!fs::exists(file) && fs::exists(root / prefab), "Undo additions and removals");
    ok(begin(root, "Large file"));
    put(file, "x");
    fs::resize_file(file, 17u * 1024 * 1024);
    put(root / script, "temporary");
    const auto task = ok(end(root))["task"];
    check(task["nonRestorable"] == Json::array({"assets/raw.bin"}), "Large files are explicitly listed");
    ok(undo(root));
    check(fs::file_size(file) == 17u * 1024 * 1024 && read(root / script) != "temporary",
          "Leave the large file and restore the rest");
}

void copies(const fs::path& root) {
    project(root);
    auto a = ok(begin(root, "First job", true)), b = ok(begin(root, "Second job", true));
    const fs::path left = a["project"].get<std::string>(), right = b["project"].get<std::string>();
    auto l = initial, r = initial;
    l["entities"][0]["name"] = "Runner";
    r["entities"][1]["name"] = "Stone";
    put(left / scene, l.dump());
    put(right / scene, r.dump());
    put(right / "scripts/Right.cpp", "int right;\n");
    check(!end(left)["ok"].get<bool>(), "A copied task needs validation");
    check(!end(left, [](auto&) { return Json{{"ok", false}}; })["ok"].get<bool>() &&
          read(root / scene) == initial.dump(), "Failed checks cannot change the main project");
    ok(end(left, [&](const fs::path& candidate) {
        check(Json::parse(read(candidate / scene)) == l, "Validate the first candidate");
        return Json{{"ok", true}};
    }));
    r["entities"][0]["name"] = "Runner";
    ok(end(right, [&](const fs::path& candidate) {
        check(Json::parse(read(candidate / scene)) == r && fs::exists(candidate / "scripts/Right.cpp"),
              "Validate the merged result with the first change included");
        return Json{{"ok", true}};
    }));
    check(Json::parse(read(root / scene)) == r && ok(list(root))["copies"].empty(),
          "Both copies merge without lost edits");
    ok(undo(root, a["id"]));
    r["entities"][0]["name"] = "Player";
    check(Json::parse(read(root / scene)) == r && fs::exists(root / "scripts/Right.cpp"),
          "Undo one copy independently");

    auto c = ok(begin(root, "Locked edit", true));
    fs::path third = c["project"].get<std::string>();
    put(third / scene, initial.dump());
    ok(setLock(root, scene, wall, true));
    check(locks(third, scene) == Json::array({wall}), "Locks are inherited by copies");
    check(!end(third, [](auto&) { return Json{{"ok", true}}; })["ok"].get<bool>() &&
          Json::parse(read(root / scene)) == r, "Locks block changed entities at merge time");
    ok(setLock(root, scene, wall, false));
    check(!end(third, [&](auto&) {
        put(root / script, "another edit");
        return Json{{"ok", true}};
    })["ok"].get<bool>(), "Concurrent changes invalidate the validation result");
}

void directions(const fs::path& root) {
    project(root);
    ok(setLock(root, scene, player, true));
    const auto pin = ok(note(root, scene, player, "Too high"))["note"];
    ok(note(root, scene, "", "Add a light here", {0, 1, 0}));
    check(!note(root, scene, "", "Unplaced")["ok"].get<bool>(), "A note needs an anchor");
    check(!setLock(root, "../other.scene", wall, true)["ok"].get<bool>(), "Reject paths outside the project");
    {
        Session session;
        ok(session.publish(root, {{"scene", scene}, {"unsaved", true}, {"selection", Json::array({player})}}));
        auto active = ok(vke::tasks::status(root));
        check(active["open"] && active["unsaved"] && active["scene"] == scene && active["selection"][0] == player,
              "The editor reports unsaved work and selection");
        check(active["notes"].size() == 2 && active["locks"].size() == 1, "Persistent directions");
    }
    check(!ok(vke::tasks::status(root))["open"].get<bool>(), "Close releases the lease");
    ok(removeNote(root, pin["id"]));
    check(ok(vke::tasks::status(root))["notes"].size() == 1, "Remove only the chosen note");
    if (auto process = ::fork(); process == 0) {
        Session session;
        ok(session.publish(root, {{"scene", scene}}));
        _exit(0);
    } else {
        int result = 0;
        ::waitpid(process, &result, 0);
        check(WIFEXITED(result) && !ok(vke::tasks::status(root))["open"].get<bool>(), "Crash releases the lease");
    }
}
} // namespace

int main() {
    char folder[] = "/tmp/vke-collab-XXXXXX";
    if (!::mkdtemp(folder)) return 1;
    const fs::path root = folder;
    try {
        randomized();
        history(root / "history");
        watcher(root / "watch");
        copies(root / "copies");
        directions(root / "directions");
    } catch (const std::exception& e) {
        std::cerr << "Failure in " << root << ": " << e.what() << '\n';
        return 1;
    }
    fs::remove_all(root);
    return failures ? 1 : 0;
}
