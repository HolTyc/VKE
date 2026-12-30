// Games with several players, each in a process of its own: what arrives at
// the others, whether a test repeats exactly, and what a failure looks like.
#include "Check.hpp"
#include "EditorDriver.hpp"
#include "Lockstep.hpp"

#include <vke/GameProcess.hpp>
#include <vke/ProjectCheck.hpp>
#include <vke/ScriptHost.hpp>

#include <nlohmann/json.hpp>

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <future>
#include <set>

namespace fs = std::filesystem;
using nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {

double since(Clock::time_point start) { return std::chrono::duration<double>(Clock::now() - start).count(); }

fs::path build(const fs::path& project) {
    for (const bool tests : {false, true}) {
        const auto result = vke::ScriptHost::build(project, project / ".vke" / (tests ? "tests.so" : "scripts.so"), false, tests);
        if (!result.ok) throw std::runtime_error(result.log);
    }
    return project;
}

fs::path netgame(const fs::path& dir) {
    fs::copy(VKE_NETGAME_DIR, dir / "netgame", fs::copy_options::recursive);
    return build(dir / "netgame");
}

json play(const fs::path& project, const std::string& test, int players, double delay = 0, double loss = 0) {
    return vke::runPlayers(project, {{"mode", "test"}, {"name", test}, {"players", players}, {"delay", delay}, {"loss", loss},
                                     {"library", (project / ".vke/scripts.so").string()}}, 60);
}

void expectPass(const json& report, const std::string& what) {
    if (!report.at("ok")) std::cerr << report.value("error", "") << '\n';
    check(report.at("ok"), what.c_str());
}

// ---------------------------------------------------------------------- wire

void wire(const fs::path&) {
    using namespace vke::net;
    auto packet = [](int from, int to) { return Packet{{playerAddress(from), 1}, {playerAddress(to), 1}, "x"}; };
    Wire slow(2, 150, 0, 1);
    slow.send(packet(0, 1));
    int steps = 0;
    while (slow.step()[1].empty()) ++steps;
    check(steps == 9, "150 ms are nine steps");

    auto received = [&](uint32_t seed) {
        Wire lossy(2, 0, 5, seed);
        std::string pattern;
        for (int i = 0; i < 20000; ++i) {
            lossy.send(packet(1, 0));
            pattern += lossy.step()[0].empty() ? '0' : '1';
        }
        return pattern;
    };
    const auto first = received(1);
    const double lost = double(std::count(first.begin(), first.end(), '0')) / double(first.size());
    check(lost > .045 && lost < .055, "5% are lost");
    check(first == received(1) && first != received(2), "The seed decides which");

    Wire three(3, 0, 0, 1);
    three.send({{playerAddress(1), 1}, {0xFFFFFFFF, 1}, "x"});
    const auto arrived = three.step();
    check(arrived[0].size() == 1 && arrived[1].empty() && arrived[2].size() == 1, "A broadcast reaches everyone else");
}

// -------------------------------------------------------------------- repeat

const json& entityOf(const json& player, const std::string& id) {
    for (const auto& e : player.at("entities"))
        if (e.at("id") == id) return e;
    throw std::runtime_error("No entity " + id + " for player " + player.at("player").dump());
}

// What everyone should agree on: the synced values, and roughly the places.
void compare(const json& report) {
    const auto& host = report.at("players").at(0);
    for (const auto& guest : report.at("players")) {
        check(guest.at("entities").size() == host.at("entities").size(), "Everyone has the same entities");
        for (const auto& e : host.at("entities")) {
            const auto& other = entityOf(guest, e.at("id"));
            for (int i = 0; i < 3; ++i)
                check(std::abs(e["position"][i].get<float>() - other["position"][i].get<float>()) < .5f, "in the same places");
            if (e.at("name") != "Pond") continue;
            const auto &mine = e["scripts"][0]["props"], &theirs = other["scripts"][0]["props"];
            for (const char* score : {"score0", "score1"}) check(mine[score] == theirs[score], "The same score");
        }
    }
}

void repeat(const fs::path& dir) {
    const auto project = build(EditorDriver::project(dir, "pond", "fireflies"));
    std::set<std::string> outcomes;
    for (const auto& [delay, loss] : {std::pair{0., 0.}, {150., 5.}}) {
        constexpr int runs = 20, lanes = 5;
        std::vector<json> reports(runs);
        std::atomic_int next = 0;
        const auto start = Clock::now();
        std::vector<std::future<void>> lane;
        for (int i = 0; i < lanes; ++i)
            lane.push_back(std::async(std::launch::async, [&, delay = delay, loss = loss] {
                for (int run; (run = next++) < runs;) reports[size_t(run)] = play(project, "Duel", 2, delay, loss);
            }));
        for (auto& l : lane) l.get();
        const double seconds = since(start);
        // Everything counts: entities, script values and the time of every event.
        std::set<std::string> different;
        for (auto& report : reports) {
            expectPass(report, "Duel");
            if (!report.at("ok")) return;
            json state;
            for (auto& player : report.at("players")) state.push_back({player.at("entities"), player.at("events")});
            different.insert(state.dump());
        }
        check(different.size() == 1, "20 runs end in the same state");
        compare(reports[0]);
        outcomes.insert(*different.begin());
        std::printf("%d runs of %.1f s at %.0f ms and %.0f%% loss: %zu outcome(s), %.1f s\n", runs,
                    reports[0].at("time").get<double>(), delay, loss, different.size(), seconds);
        for (const char* test : {"BumpAndRematch", "LateAndLost"})
            expectPass(play(project, test, test[0] == 'L' ? 3 : 2, delay, loss), test);
    }
    check(outcomes.size() == 2, "Delay and loss make a difference");
}

// --------------------------------------------------------------- replication

void replication(const fs::path& dir) {
    const auto project = netgame(dir);
    for (const auto& [delay, loss] : {std::pair{0., 0.}, {150., 5.}, {60., 20.}}) {
        const auto what = " at " + std::to_string(int(delay)) + " ms and " + std::to_string(int(loss)) + "%";
        expectPass(play(project, "Everything", 2, delay, loss), "Prefabs, values, requests and scenes" + what);
        expectPass(play(project, "Collected", 2, delay, loss), "Joining late and the end of a session" + what);
    }
    const auto uneven = play(project, "Uneven", 3);
    expectPass(uneven, "Players may end at different times");
    for (const auto& player : uneven.at("players"))
        check(player.at("ticks") == uneven["players"][2]["ticks"], "They play on until the last one is done");
}

// -------------------------------------------------------------------- faults

void faults(const fs::path& dir) {
    const auto project = netgame(dir);
    const std::tuple<const char*, int, double, const char*> cases[] = {
        {"Crash", 3, 4, "Player 1: Game crashed (Segmentation fault) in Crash.test at tests/Net.cpp:"},
        {"Hang", 3, 9, "Player 1: Game timed out in Hang.test at tests/Net.cpp:"},
        {"Expect", 1, 4, "Player 1: this is not the host"},
        {"Throw", 1, 4, "Player 1: Keys.onUpdate on Keys failed: the key broke off"},
    };
    std::vector<std::future<std::pair<json, double>>> runs;
    for (const auto& entry : cases)
        runs.push_back(std::async(std::launch::async, [&project, name = std::get<0>(entry)] {
            const auto start = Clock::now();
            auto report = play(project, name, 2);
            return std::pair{std::move(report), since(start)};
        }));
    for (size_t i = 0; i < runs.size(); ++i) {
        const auto [report, seconds] = runs[i].get();
        const auto& [name, exit, limit, message] = cases[i];
        const auto error = report.value("error", "");
        std::printf("%s: %.1f s, %s\n", name, seconds, error.c_str());
        check(!report.at("ok") && report.at("exit") == exit, "A failure of one player fails the test");
        check(error.starts_with(message), "The report names the player and the place");
        check(seconds < limit, "The others do not play on");
        check(report.at("players").size() == 2 && !report["players"][0].at("ok"), "Both players are in the report");
    }
}

// --------------------------------------------------------------------- check

void authority(const fs::path& dir) {
    const auto project = netgame(dir);
    auto edit = [&](const char* file, const std::function<void(std::string&)>& change) {
        std::string text, error;
        vke::readFile(project / file, text);
        change(text);
        vke::writeFileAtomic(project / file, text, error);
    };
    auto warnings = [&] {
        build(project);
        const auto schema = vke::runGame(project, {{"mode", "schema"}, {"library", (project / ".vke/scripts.so").string()}});
        std::set<std::string> found;
        for (const auto& issue : vke::checkProject(project, schema.at("scripts"))) {
            check(issue.at("severity") == "warning", "Only a warning, since the game still runs");
            found.insert(issue.at("code").get<std::string>() + " " + issue.at("file").get<std::string>());
        }
        return found;
    };
    check(warnings().empty(), "A correct project");
    edit("scenes/main.scene", [](std::string& text) { text.replace(text.find("\"network\": {},"), 14, ""); });
    edit("prefabs/Robot.prefab", [](std::string& text) { text.insert(text.find("\"camera\""), "\"network\": {}, "); });
    edit("scripts/Game.cpp", [](std::string& text) {
        text.replace(text.find("own = mine()"), 12, "own = true");
        for (size_t at; (at = text.find("if (mine())")) != std::string::npos;) text.erase(at, 11);
    });
    check(warnings() == std::set<std::string>{"network-part prefabs/Robot.prefab", "no-authority scripts/Game.cpp",
                                            "not-networked scenes/main.scene"}, "Find what breaks ownership");
}

// ----------------------------------------------------------------------- udp

// A real game, as people start it.
struct Process {
    pid_t pid = -1;
    fs::path log;

    Process(const fs::path& project, const std::string& role, const fs::path& output) : log(output) {
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, log.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0600);
        const std::string player = std::string(VKE_PLAYER_DIR) + "/vke-player", folder = project.string();
        char* argv[] = {const_cast<char*>(player.c_str()), const_cast<char*>(folder.c_str()), nullptr};
        ::setenv("FIREFLIES", role.c_str(), 1);
        if (posix_spawn(&pid, player.c_str(), &actions, nullptr, argv, environ)) throw std::runtime_error("Cannot start " + player);
        posix_spawn_file_actions_destroy(&actions);
    }
    ~Process() { kill(); }
    void kill() {
        if (pid <= 0) return;
        ::kill(pid, SIGKILL);
        ::waitpid(std::exchange(pid, -1), nullptr, 0);
    }
    std::string text() const {
        std::string out;
        vke::readFile(log, out);
        return out;
    }
    bool says(const std::string& line, double seconds) const {
        for (const auto start = Clock::now(); since(start) < seconds; std::this_thread::sleep_for(std::chrono::milliseconds(20)))
            if (text().find(line) != std::string::npos) return true;
        std::cerr << "No \"" << line << "\" in:\n" << text();
        return false;
    }
};

void udp(const fs::path& dir) {
    // The same game as in repeat(), packaged like a finished one.
    const auto project = EditorDriver::project(dir, "pond", "fireflies");
    const auto built = vke::ScriptHost::build(project, project / "scripts.so", true);
    if (!built.ok) throw std::runtime_error(built.log);
    const auto start = Clock::now();
    Process host(project, "host", dir / "host.log");
    if (!host.says("listening on UDP port ", 20)) return check(false, "The host listens");
    const auto text = host.text();
    const std::string port = text.substr(text.find("UDP port ") + 9, 5);
    Process guest(project, "127.0.0.1:" + port, dir / "guest.log");
    check(guest.says("connected to 127.0.0.1:" + port + " as peer 1", 20), "Two processes connect");
    for (const Process* game : {&host, &guest})
        check(game->says("GREEN is in the pond", 5) && game->says("ORANGE is in the pond", 5), "and see each other's frog");
    std::printf("Both frogs in both games after %.1f s, through UDP port %s\n", since(start), port.c_str());
    guest.kill();
    check(host.says("peer 1 timed out", 10), "The host notices a player who vanishes");
}

// ---------------------------------------------------------------- exceptions

void exceptions(const fs::path& dir) {
    const auto project = EditorDriver::project(dir, "trouble", "basic2d");
    std::string error;
    vke::writeFileAtomic(project / "scripts/Trouble.cpp", R"(#include <vke/Script.hpp>
#include <stdexcept>
#include <vector>
class Trouble : public vke::Script {
public:
    float after = .2f;
    void onUpdate(float dt) override {
        if ((after -= dt) < 0) (void)std::vector<int>().at(3);
    }
    void onDestroy() override { throw std::runtime_error("no goodbye"); }
    VKE_SCRIPT(Trouble, VKE_PROPERTY(after))
};
class Early : public vke::Script {
public:
    void onStart() override { throw 5; }
    VKE_SCRIPT(Early)
};
)", error);
    std::string scene;
    vke::readFile(project / "scenes/main.scene", scene);
    json data = json::parse(scene);
    for (auto& e : data["entities"])
        if (e.at("name") == "Platform") e["scripts"] = json::array({{{"type", "Trouble"}}, {{"type", "Early"}}});
    vke::writeFileAtomic(project / "scenes/main.scene", data.dump(), error);

    EditorDriver editor(project);
    const float angle = editor.entity("Spinner").transform().rotation.z;
    editor.play();
    editor.build();
    editor.frames(60);
    check(editor.playing(), "Play goes on after an exception");
    check(editor.entity("Spinner").transform().rotation.z > angle + 45, "and so do the other scripts");
    auto count = [&](const std::string& text) {
        const auto all = editor.console();
        int n = 0;
        for (size_t at = 0; (at = all.find(text, at)) != std::string::npos; ++at) ++n;
        return n;
    };
    check(count("Trouble.onUpdate on Platform failed: vector::_M_range_check") == 1, "Report script, entity and hook, once");
    check(count("Early.onStart on Platform failed: unknown exception") == 1, "Anything can be thrown");
    editor.stop();
    check(count("Trouble.onDestroy on Platform failed: no goodbye") == 1, "Also when the scene ends");
    check(!editor.playing() && editor.scene().findByName("Platform"), "Back to editing");
    editor.play();
    editor.frames(60);
    check(count("Trouble.onUpdate on Platform failed") == 2, "Play starts it again");
    editor.stop();

    // A finished game does not blame the graphics driver either.
    const auto built = vke::ScriptHost::build(project, project / "scripts.so", true);
    if (!built.ok) throw std::runtime_error(built.log);
    Process game(project, "", dir / "game.log");
    check(game.says("Trouble.onUpdate on Platform failed", 20), "The game prints the same report");
    check(::kill(game.pid, 0) == 0 && ::waitpid(game.pid, nullptr, WNOHANG) == 0, "and keeps running");
    check(game.text().find("graphics driver") == std::string::npos, "without a word about Vulkan");
}

} // namespace

int main(int argc, char** argv) {
    ::setenv("VKE_HEADLESS", "1", 1);
    char pattern[] = "/tmp/vke-network-test-XXXXXX";
    const fs::path dir = ::mkdtemp(pattern);
    ::setenv("XDG_CONFIG_HOME", dir.c_str(), 1);

    try { // only a missing driver is a reason to skip
        vke::Window window(64, 64, "probe");
        vke::VulkanContext context(window);
    } catch (const std::exception& ex) {
        std::cerr << "Skipped, no headless Vulkan: " << ex.what() << '\n';
        return 77;
    }
    const std::string suite = argc > 1 ? argv[1] : "all";
    try {
        for (auto [name, run] : {std::pair{"wire", wire}, {"repeat", repeat}, {"replication", replication}, {"faults", faults}, {"authority", authority},
                                 {"udp", udp}, {"exceptions", exceptions}}) {
            if (suite != "all" && suite != name) continue;
            fs::create_directory(dir / name);
            run(dir / name);
        }
    } catch (const std::exception& ex) {
        std::cerr << "FAILED: " << ex.what() << '\n';
        ++failures;
    }
    fs::remove_all(dir);
    return failures ? 1 : 0;
}
