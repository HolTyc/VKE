// Runs the real `vke` tool on copies of the templates, the way an agent does.
#include <vke/File.hpp>
#include <nlohmann/json.hpp>

#include <atomic>
#include <csignal>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <future>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

const fs::path tool = VKE_TOOL;

void check(bool value, const std::string& message) {
    if (!value) throw std::runtime_error("FAILED: " + message);
}

void write(const fs::path& file, const std::string& text) {
    std::string error;
    fs::create_directories(file.parent_path());
    check(vke::writeFileAtomic(file, text, error), "Write a test file");
}

std::string read(const fs::path& file) {
    std::string text;
    check(vke::readFile(file, text), "Read a test file");
    return text;
}

std::string shell(const std::string& command) {
    std::string out;
    FILE* pipe = popen(command.c_str(), "r");
    char buffer[4096];
    while (const size_t n = fread(buffer, 1, sizeof(buffer), pipe)) out.append(buffer, n);
    pclose(pipe);
    return out;
}

std::string quoted(const std::string& text) {
    std::string out = "'";
    for (char c : text) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

json vke(const fs::path& project, const std::vector<std::string>& args) {
    std::string command = quoted(tool.string()) + " --project " + quoted(project.string()) + " --json";
    for (const auto& arg : args) command += " " + quoted(arg);
    const auto text = shell(command + " 2>/dev/null");
    auto result = json::parse(text, nullptr, false);
    if (!result.is_object()) std::cerr << command << "\n" << text << "\n";
    check(result.is_object(), "The tool prints JSON");
    return result;
}

fs::path create(const fs::path& dir, const std::string& name) {
    const auto project = dir / name;
    check(vke(dir, {"new", project.string(), "--template", name}).at("ok"), "Create a project");
    return project;
}

void script(const fs::path& project, const std::string& code) {
    write(project / "scripts/Broken.cpp", "#include <vke/Script.hpp>\nclass Broken : public vke::Script {\npublic:\n" + code +
                                              "\n    VKE_SCRIPT(Broken)\n};\n");
    write(project / "scenes/main.scene", R"({"version":2,"entities":[
        {"id":"00000000000000aa","name":"Culprit","scripts":[{"type":"Broken"}]}]})");
}

// A crash or hang names the script, the hook, the entity and the line.
void crashes(const fs::path& dir) {
    const auto project = create(dir, "empty");
    script(project, "    int* gone = nullptr;\n    void onUpdate(float) override {\n        *gone = 3;\n    }");
    auto result = vke(project, {"play", "--duration", "0.2"});
    auto text = result.dump();
    check(!result.at("ok") && result.at("exit") == 3, "A null pointer ends the run with exit code 3");
    for (const char* part : {"Broken", "onUpdate", "Culprit", "scripts/Broken.cpp"})
        check(text.find(part) != std::string::npos, std::string("The crash report names ") + part);
    check(text.find("\"line\":6") != std::string::npos, "The crash report has the line");

    script(project, "    void onStart() override { for (volatile int i = 0;; i = i + 1) {} }");
    const auto start = std::chrono::steady_clock::now();
    result = vke(project, {"play", "--duration", "0.2", "--timeout", "2"});
    text = result.dump();
    check(!result.at("ok") && result.at("exit") == 3, "An endless loop is stopped");
    check(text.find("onStart") != std::string::npos && text.find("Broken") != std::string::npos, "The loop is located");
    check(std::chrono::steady_clock::now() - start < std::chrono::seconds(20), "The time limit holds");

    // Things a script leaves behind must not outlive its library.
    script(project, "    void onStart() override {\n        input().source = [this](const std::string&) { return float(entity().id()); };\n    }");
    result = vke(project, {"play", "--duration", "0.2"});
    check(result.at("ok"), "A forgotten input source does not crash on exit");
}

// Twenty runs of a real game end in the same state, and a broken game fails
// its test with a message that explains it.
void repeats(const fs::path& dir) {
    const auto project = create(dir, "pickup");
    const auto state = [&] {
        auto result = vke(project, {"test", "CollectEveryCoin"});
        if (!result.at("ok")) std::cerr << result.dump(2) << "\n";
        check(result.at("ok"), "A playtest wins the Pickup template");
        json run = result.at("tests").at(0);
        return json{{"time", run["time"]}, {"entities", run["entities"]}, {"events", run["events"]}};
    };
    const json first = state(); // compiles
    for (int round = 0; round < 5; ++round) {
        std::vector<std::future<json>> runs;
        for (int i = 0; i < 4; ++i) runs.push_back(std::async(std::launch::async, state));
        for (auto& run : runs) check(run.get() == first, "Every run ends in the same state");
    }

    auto source = read(project / "scripts/Player.cpp");
    const auto at = source.find("9.5f");
    check(at != std::string::npos, "The jump speed is in Player.cpp");
    source.replace(at, 4, "4.0f");
    write(project / "scripts/Player.cpp", source);
    auto scene = json::parse(read(project / "scenes/main.scene"));
    for (auto& e : scene["entities"])
        if (e.contains("scripts"))
            for (auto& s : e["scripts"])
                if (s["type"] == "Player" && s.contains("props")) s["props"].erase("jump");
    write(project / "scenes/main.scene", scene.dump(2));
    const auto result = vke(project, {"test", "CollectEveryCoin"});
    const auto text = result.dump();
    check(!result.at("ok") && result.at("exit") == 1, "A jump that is too low fails the test");
    check(text.find("Player height=") != std::string::npos && text.find("Player at ") != std::string::npos,
          "The failure names the player's position");
    check(result.at("tests").at(0).at("pictures").size() == 1, "The failure has a picture");
}

// The MCP server answers with the same results, and pictures as images.
void server(const fs::path& dir) {
    const auto project = create(dir, "basic2d");
    const auto call = [](int id, const std::string& name, const json& arguments) {
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"},
                    {"params", {{"name", name}, {"arguments", arguments}}}}.dump() + "\n";
    };
    write(dir / "in.jsonl",
          R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})" "\n"
          R"({"jsonrpc":"2.0","method":"notifications/initialized"})" "\n"
          R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})" "\n" +
          call(3, "vke_check", json::object()) + call(4, "vke_shot", json::object()) +
          call(5, "vke_docs", {{"topic", "scripts"}}) + call(6, "vke_check", {{"typo", 1}}) + "not json\n" +
          call(7, "vke_new", {{"dir", (dir / "flat").string()}, {"2d", true}}) +
          call(8, "vke_shot", {{"project", create(dir,"basic3d").string()}, {"from","0,1,4"}, {"to","0,1,0"}, {"fov",50}}));
    const auto text = shell("cd " + quoted(project.string()) + " && " + quoted(tool.string()) + " mcp < " +
                            quoted((dir / "in.jsonl").string()) + " 2>/dev/null");
    std::vector<json> replies;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) replies.push_back(json::parse(line));
    check(replies.size() == 9, "One reply for each request, none for notifications");
    check(replies[0]["result"]["protocolVersion"] == "2025-06-18", "Agree on a protocol version");
    check(replies[1]["result"]["tools"].size() > 15, "List the tools");
    check(replies[2]["result"]["isError"] == false, "Check through MCP");
    const auto& content = replies[3]["result"]["content"];
    check(content.size() == 2 && content[1]["type"] == "image" &&
              content[1]["data"].get<std::string>().starts_with("iVBOR"), "A shot is returned as PNG");
    check(replies[4]["result"]["structuredContent"]["text"].get<std::string>().size() > 500, "Read a topic");
    check(replies[5].contains("error") && replies[6].contains("error"), "Report wrong arguments and invalid JSON");
    check(replies[8]["result"]["structuredContent"]["pictures"][0]["fov"] == 50, "MCP accepts a free shot camera");
    check(replies[7]["result"]["structuredContent"]["template"] == "empty2d", "Create an empty 2D game through MCP");
}

// Killing the tool at any moment leaves files that load, and no stuck lock.
void killed(const fs::path& dir) {
    const auto project = create(dir, "empty");
    int finished = 0, stopped = 0;
    const std::vector<std::vector<std::string>> commands = {
        {"scene", "edit", R"([{"create":{"name":"Box","transform":{"position":[1,2,3]}}}])"},
        {"task", "begin", "Killed"}, {"task", "end"}, {"task", "undo"}, {"task", "begin", "Copy", "--copy"}};
    for (int i = 0; i < 300; ++i) {
        const auto& args = commands[i % commands.size()];
        const pid_t child = fork();
        if (!child) {
            std::vector<std::string> all{tool.string(), "--project", project.string()};
            all.insert(all.end(), args.begin(), args.end());
            std::vector<char*> argv;
            for (auto& a : all) argv.push_back(a.data());
            argv.push_back(nullptr);
            if (!freopen("/dev/null", "w", stdout) || !freopen("/dev/null", "w", stderr)) _exit(1);
            execv(argv[0], argv.data());
            _exit(127);
        }
        std::this_thread::sleep_for(std::chrono::microseconds((i * 397) % 6000));
        kill(child, SIGKILL);
        int status = 0;
        waitpid(child, &status, 0);
        (WIFSIGNALED(status) ? stopped : finished) += 1;
        const auto checked = vke(project, {"scene", "list"});
        check(checked.at("ok"), "The scene loads after a kill");
        check(vke(project, {"task", "list"}).at("ok"), "The history loads after a kill");
    }
    check(stopped > 50, "Some commands were interrupted");
    check(vke(project, {"check"}).at("ok"), "The project is still valid");
    if (!vke(project, {"task", "list"}).at("active").is_null())
        check(vke(project, {"task", "end"}).at("ok"), "The open task can be closed");
    check(vke(project, {"scene", "edit", R"([{"create":{"name":"After"}}])"}).at("ok"), "Editing still works");
    std::cout << stopped << " commands killed, " << finished << " finished first\n";
}

void mouseLook(const fs::path& dir) {
    const auto project = create(dir, "firstperson");
    const auto timeline = dir / "look.json";
    write(timeline, R"({"duration":0.11666667,"events":[{"at":0,"moveMouse":[80,-25]},{"at":0,"moveMouse":[20,-25]}]})");
    const auto native = vke(project, {"test", "MouseLook"});
    const auto replay = vke(project, {"play", "--input", timeline.string()});
    check(native.at("ok") && replay.at("ok"), "Run captured mouse look in a native test and a timeline");
    check(native.at("tests").at(0).at("entities") == replay.at("entities"), "The camera and player end in the same pose");
    write(timeline, R"([{"at":0,"moveMouse":[10]}])");
    const auto bad = vke(project, {"play", "--input", timeline.string()});
    check(!bad.at("ok") && bad.at("error").get<std::string>().find("[dx, dy]") != std::string::npos,
          "Malformed motion reports the required pair of offsets");
}

// The game stands still while its menu responds, and goes on in slow motion.
void ownTime(const fs::path& dir) {
    const auto project = dir / "time";
    check(vke(dir, {"new", project.string(), "--2d"}).at("ok"), "Create a project");
    write(project / "scripts/Time.cpp", R"(#include <vke/Script.hpp>
struct Runner : vke::Script {
    int updates = 0;
    void onFixedUpdate(float) override { body()->velocity = {2, 0, 0}; }
    void onUpdate(float) override { ++updates; }
    VKE_SCRIPT(Runner, VKE_PROPERTY(updates))
};
struct Menu : vke::Script {
    float seconds = 0;
    bool realTime() const override { return true; }
    void onUpdate(float dt) override {
        seconds += dt;
        auto& slow = *scene().findByName("Slow")->get<vke::UIComponent>();
        if (input().pressed("fire")) setPaused(true), slow.focus();
        if (slow.clicked) setPaused(false), setTimeScale(.5f);
        if (input().pressed("jump") && !paused()) setTimeScale(0);
    }
    VKE_SCRIPT(Menu, VKE_PROPERTY(seconds))
};
)");
    write(project / "scenes/main.scene", R"({"version":2,"entities":[
        {"id":"0000000000000001","name":"Camera","camera":{},"scripts":[{"type":"Menu"}]},
        {"id":"0000000000000002","name":"Runner","rigidBody":{"gravityScale":0},"scripts":[{"type":"Runner"}]},
        {"id":"0000000000000003","name":"Slow","ui":{"kind":"button"}}]})");
    write(dir / "time.json", R"({"duration":4.05,"events":[{"at":1,"press":"MouseLeft"},{"at":2,"press":"Enter"}]})");
    const auto where = [&](const std::string& until) {
        auto run = json::parse(read(dir / "time.json"));
        run["duration"] = std::stod(until);
        auto events = json::array();
        for (const auto& e : run["events"])
            if (e["at"].get<double>() < std::stod(until)) events.push_back(e);
        run["events"] = events;
        write(dir / "part.json", run.dump());
        const auto result = vke(project, {"play", "--input", (dir / "part.json").string()});
        check(result.at("ok"), "Play " + until + " seconds");
        json found;
        for (const auto& e : result.at("entities")) found[e.at("name").get<std::string>()] = e;
        return found;
    };
    const auto x = [](const json& entities) { return entities.at("Runner").at("position").at(0).get<float>(); };
    const auto near = [](float a, float b) { return std::abs(a - b) < .06f; };
    const auto before = where("1.05"), paused = where("1.95"), slow = where("2.05"), after = where("3.05");
    check(near(x(before), 2) && x(paused) == x(before), "A pause stops the game");
    check(before.at("Runner").at("scripts").at(0).at("props").at("updates") == paused.at("Runner").at("scripts").at(0).at("props").at("updates") &&
              near(paused.at("Camera").at("scripts").at(0).at("props").at("seconds"), 1.95f), "but not its menu, which got the button's click");
    check(near(x(after) - x(slow), 1), "Then a second of slow motion is half as far");
    write(dir / "zero.json", R"({"duration":1,"events":[{"at":0.5,"press":"Space"}]})");
    const auto zero = vke(project, {"play", "--input", (dir / "zero.json").string()});
    check(zero.at("ok") && zero.at("warnings").dump().find("setPaused(true)") != std::string::npos, "A time scale of 0 is refused with advice");
}

// One tune through title, level and retry. Other sounds end with their scene.
void music(const fs::path& dir) {
    const auto project = create(dir, "courier");
    write(dir / "shift.json", R"({"duration":3,"events":[{"at":0.5,"press":"Enter"},{"at":1,"press":"Space"},{"at":1.5,"press":"R"},{"at":2.2,"press":"R"}]})");
    const auto result = vke(project, {"play", "--input", (dir / "shift.json").string()});
    int tunes = 0, jumps = 0, scenes = 0;
    for (const auto& e : result.at("events")) {
        tunes += e.at("kind") == "sound" && e.at("message") == "assets/night.wav";
        jumps += e.at("kind") == "sound" && e.at("message") == "assets/jump.wav";
        scenes += e.at("kind") == "scene";
    }
    check(result.at("ok") && scenes == 3 && jumps == 1, "Start a route and try it again twice");
    check(tunes == 1, "The music started once");
}

// How fast a scene runs, without a window and without writing pictures.
void bench(const fs::path& dir) {
    const auto project = create(dir, "firstperson");
    write(dir / "walk.json", R"({"events":[{"at":0.2,"hold":"move_y"},{"at":0.6,"shot":"walk"}]})");
    const auto result = vke(project, {"bench", "--at", "0.5", "--frames", "40", "--width", "640", "--height", "360", "--input", (dir / "walk.json").string()});
    check(result.at("ok") && result.at("width") == 640 && result.at("height") == 360 && result.at("from") == .5 && result.at("frames") == 40,
          "Measure a moment at a size");
    check(result.at("draws") > 5 && result.at("objects") > result.at("draws") && result.at("triangles") > 1000 &&
              !fs::exists(project / ".vke/shots"), "Count what was drawn, without writing the pictures of the timeline");
    for (const char* part : {"frame", "update", "draw"}) {
        const auto& t = result.at("milliseconds").at(part);
        check(t.at("median") > 0 && t.at("median") <= t.at("p99") && t.at("p99") <= t.at("worst") && t.at("worst") < 1000, std::string("Times of ") + part);
    }
    const auto& gpu = result.at("milliseconds").at("gpu");
    check(gpu.is_null() || gpu.at("median") > 0, "Time of the GPU, where the driver tells it");
    check(vke(project, {"bench", "--entity", "Player"}).at("exit") == 2 && vke(project, {"bench", "--frames", "0"}).at("exit") == 2, "Refuse wrong options");
    const auto flat = create(dir, "fireflies");
    const auto pond = vke(flat, {"bench", "--scene", "scenes/pond.scene", "--at", "1", "--frames", "10"});
    check(pond.at("ok") && pond.at("width") == 1920 && pond.at("objects") > 10 && pond.at("triangles") >= 2 * pond.at("objects").get<int>(),
          "2D scenes as well, at full size by default");
}

// Small things that cost agents time when they made games.
void details(const fs::path& dir) {
    mouseLook(dir);
    const auto camera = create(dir, "basic3d");
    auto shot = vke(camera, {"shot","--from","-1,4,0","--to","-1,0,0","--fov","35","--ids"});
    check(shot.at("ok") && shot.at("pictures")[0]["fov"] == 35 && shot.at("pictures")[0]["from"][0] == -1,
          "Vertical free camera with negative coordinates and a chosen lens");
    auto series = vke(camera, {"shot","--from","0,1,4","--to","0,1,0","--frames","3","--step",".001,0,0"});
    const auto& frames = series.at("pictures");
    check(series.at("ok") && frames.size() == 3 && frames[0]["time"] == frames[2]["time"] &&
          std::abs(frames[2]["from"][0].get<double>() - .002) < 1e-8 &&
          frames[2]["from"][0] == frames[2]["to"][0] && fs::exists(frames[2]["file"].get<std::string>()),
          "A camera series translates both endpoints without advancing time");
    check(vke(camera, {"shot","--from","0,1,4","--to","0,1,0","--frames","3"}).at("exit") == 2,
          "A camera series needs a step");
    write(camera / "tests/Rate.cpp", R"(#include <vke/Test.hpp>
VKE_TEST(Rate) {
    load();
    run(1.f / 165);
    expect(time() == 0, "Too short at 60");
    frameRate(165);
    run(1.f / 165);
    expect(time() == 1.f / 165, "One frame at 165");
})");
    const auto rate = vke(camera, {"test", "Rate"});
    check(rate.at("ok") && rate.at("tests")[0]["warnings"].dump().find("shorter than one frame") != std::string::npos,
          "Warn when run advances no frames");
    for (const char* to : {"0,0", "nan,1,2", "0,0,0"})
        check(vke(camera, {"shot","--from","0,0,0","--to",to}).at("exit") == 2, "Reject invalid target");
    check(vke(camera, {"shot","--fov","90"}).at("exit") == 2, "Lens needs a free camera");
    const auto project = create(dir, "pickup");
    check(read(project / "AGENTS.md").find("`" + tool.string() + "`") != std::string::npos, "A project elsewhere names the whole path of the tool");
    const auto repository = fs::path(VKE_TEMPLATES).parent_path().parent_path().parent_path();
    if (*tool.lexically_relative(repository).begin() != "..") {
        std::string pattern = (tool.parent_path() / "cli-project-XXXXXX").string();
        const fs::path near = mkdtemp(pattern.data());
        const auto text = read(create(near, "empty") / "AGENTS.md");
        fs::remove_all(near);
        check(text.find("`../../vke`") != std::string::npos && text.find(repository.string()) == std::string::npos,
              "A project in the repository names the tool relative to itself");
    }
    const auto text = vke(project, {"docs", "input"}).at("text").get<std::string>();
    check(text.find("PadStart") != std::string::npos && text.find("Backspace") != std::string::npos, "The input topic lists every binding");
    check(vke(project, {"schema", "particles"}).at("schema").at("class") == "vke::ParticleEmitterComponent", "The schema names the C++ class");
    check(vke(project, {"schema", "entity"}).at("schema").at("fields").contains("active"), "and what every entity has");
    check(vke(project, {"test", "EveryCoin"}).at("tests").size() == 1, "Find a test by a part of its name");
    check(vke(project, {"test", "Nothing"}).at("error").get<std::string>().find("CollectEveryCoin") != std::string::npos, "List the tests when none fits");

    write(dir / "run.json", R"({"duration":1,"events":[{"at":0.8,"shot":"late"},{"at":0.1,"hold":"move_x"},{"at":0.4,"release":"move_x"}]})");
    auto result = vke(project, {"play", "--input", (dir / "run.json").string()});
    check(result.at("ok") && result.at("ticks") == 60 && result.at("pictures").size() == 1, "Events may be in any order");

    auto settings = json::parse(read(project / "project.json"));
    settings["shaders"] = json::parse(R"([{"name":"a","vert":"shaders/instanced.vert","frag":"shaders/basic.frag"},
                                          {"name":"b","vert":"shaders/skinned.vert","frag":"shaders/basic.frag","skinned":true}])");
    write(project / "project.json", settings.dump());
    check(vke(project, {"check"}).at("ok"), "Shaders of the engine can be used by their source name");

    write(project / "scripts/Unfinished.cpp", "#include <vke/Script.hpp>\nclass Unfinished {");
    result = vke(project, {"scene", "edit", R"([{"create":{"name":"Mark"}}])"});
    check(result.at("ok") && result.at("diagnostics").size() == 1 && vke(project, {"scene", "get", "Mark"}).at("ok"),
          "Edit a scene while a script does not compile, with a warning");
    result = vke(project, {"scene", "edit", R"([{"entity":"Nobody","delete":true}])"});
    check(!result.at("ok") && result.at("message") == "Nothing was changed.", "Say when nothing was changed");
}

// Every template is valid and passes its own playtests, straight after "new".
void templates(const fs::path& dir) {
    const auto flat = dir / "flat";
    check(!vke(dir, {"new", flat.string(), "--2d", "--template", "empty"}).at("ok") && !fs::exists(flat),
          "Conflicting template choices leave the destination untouched");
    check(vke(dir, {"new", flat.string(), "--2d"}).at("template") == "empty2d", "Create an empty 2D game");
    const auto entities = json::parse(read(flat / "scenes/main.scene")).at("entities");
    check(entities.size() == 1 && entities[0].at("camera").at("orthoSize") > 0 &&
          json::parse(read(flat / "project.json")).at("dimension") == "2D" && vke(flat, {"check"}).at("ok"),
          "An empty 2D game has just an orthographic camera and passes validation");

    write(flat / "scripts/Ball.hpp", R"(#pragma once
#include <vke/Script.hpp>
struct Ball : vke::Script {
    float range = 1, initial = 0;
    int starts = 0;
    void onStart() override { ++starts; initial = range; }
    VKE_SCRIPT(Ball, VKE_PROPERTY(range))
};
)");
    write(flat / "scripts/Thrower.cpp", R"(#include "Ball.hpp"
struct Thrower : vke::Script {
    void onStart() override {
        auto* e = spawn("prefabs/Ball.prefab", {});
        auto* b = e ? e->script<Ball>() : nullptr;
        if (b && b->range == 3 && !b->starts) b->range = 4;
    }
    VKE_SCRIPT(Thrower)
};
)");
    write(flat / "prefabs/Ball.prefab", R"({"version":2,"entities":[
        {"id":"0000000000000002","name":"Ball","scripts":[{"type":"Ball","props":{"range":3}}]}]})");
    write(flat / "scenes/main.scene", R"({"version":2,"entities":[
        {"id":"0000000000000001","name":"Player","camera":{"primary":true},"scripts":[{"type":"Thrower"}]}]})");
    write(flat / "tests/Spawn.cpp", R"(#include <vke/Test.hpp>
#include "../scripts/Ball.hpp"
VKE_TEST(Spawn) {
    load();
    run(.1f);
    auto* b = entity("Ball").script<Ball>();
    expect(b && b->starts == 1 && b->initial == 4, "onStart saw the override exactly once");
    expect(!entity("Player").script<Ball>(), "wrong class returns null");
}
)");
    const auto spawn = vke(flat, {"test", "Spawn"});
    if (!spawn.at("ok")) std::cerr << spawn.dump(2) << "\n";
    check(spawn.at("ok"), "Configure a spawned script before onStart and read it from a test");

    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(VKE_TEMPLATES)) names.push_back(entry.path().filename().string());
    check(names.size() >= 8, "Find the templates");
    std::atomic_size_t next = 0;
    std::vector<std::future<void>> workers;
    for (int i = 0; i < 3; ++i)
        workers.push_back(std::async(std::launch::async, [&] {
            for (size_t n; (n = next++) < names.size();) {
                const auto project = create(dir, names[n]);
                const auto result = vke(project, {"test", "--timeout", "60"});
                if (!result.at("ok") || result.at("tests").empty() || !result.at("diagnostics").empty())
                    std::cerr << result.dump(2).substr(0, 4000) << "\n";
                check(result.at("ok"), names[n] + " passes its playtests");
                check(!result.at("tests").empty(), names[n] + " has playtests");
                check(result.at("diagnostics").empty(), names[n] + " has no warnings");
                for (const char* file : {"AGENTS.md", "CLAUDE.md", "GAME.md", "art/STYLE.md", ".gitignore"})
                    check(fs::exists(project / file), names[n] + " comes with " + file);
                check(read(project / "AGENTS.md").find("{{") == std::string::npos, "Placeholders are filled in");
            }
        }));
    for (auto& worker : workers) worker.get();
}

} // namespace

int main(int argc, char** argv) try {
    const std::string suite = argc > 1 ? argv[1] : "";
    std::string pattern = (fs::temp_directory_path() / "vke-cli-XXXXXX").string();
    const fs::path dir = mkdtemp(pattern.data());
    if (suite == "crashes") crashes(dir);
    else if (suite == "repeats") repeats(dir);
    else if (suite == "server") server(dir);
    else if (suite == "killed") killed(dir);
    else if (suite == "templates") templates(dir);
    else if (suite == "details") details(dir);
    else if (suite == "time") ownTime(dir);
    else if (suite == "music") music(dir);
    else if (suite == "bench") bench(dir);
    else return 2;
    fs::remove_all(dir);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
