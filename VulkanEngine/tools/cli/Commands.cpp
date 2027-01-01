#include "Commands.hpp"

#include "Package.hpp"
#include "Project.hpp"
#include <vke/File.hpp>
#include <vke/GameProcess.hpp>
#include <vke/Input.hpp>
#include <vke/Scene.hpp>
#include <vke/SceneEdit.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/Schema.hpp>
#include <vke/Senses.hpp>
#include <vke/Tasks.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

namespace tools {
namespace {
constexpr auto usage = R"(vke [--project DIR] COMMAND [--json]
  new DIR [--template NAME | --2d]       scaffold a game (default pickup, --2d for empty 2D)
  check | build                           validate or compile project code
  schema [COMPONENT|SCRIPT|entity|timeline] | docs [TOPIC]
  scene list | get [NAME|ID ...] | edit JSON   [--scene scenes/main.scene]
  shot [--at SEC] [--width N --height N] [--entity NAME] [--view front|side|top|all] [--cut off|N] [--ids] [--out FILE.png]
       [--from X,Y,Z --to X,Y,Z [--fov DEGREES] [--frames N --step X,Y,Z]]
  ask distance A B | size A | below A|X,Y,Z | visible [A|X,Y,Z]   [--at SEC]
  level [--player NAME] [--speed N] [--jump HEIGHT] [--at SEC]    find mistakes in a 3D level
  play [--input TIMELINE.json] [--duration SEC] [--seed N] [--debug]
  bench [--at SEC] [--frames N] [--width N --height N] [--input TIMELINE.json]   how fast a scene runs
  test [NAME] [--timeout SEC]             run native C++ playtests
  task begin TITLE [--copy] | end | list | undo [ID]
  note TEXT [--entity ID | --position '[x,y,z]'] | note remove ID
  lock ID | unlock ID | status | art check
  package [OUTDIR] | mcp
Use 'vke docs' for examples. Only build or run trusted native projects.)";

struct Options {
    std::vector<std::string> positional;
    std::map<std::string, std::string> flags;
    explicit Options(const std::vector<std::string>& args) {
        bool end = false;
        for (size_t i = 0; i < args.size(); ++i) {
            auto key = args[i];
            if (key == "--") { end = true; continue; }
            if (end || !key.starts_with("--")) { positional.push_back(key); continue; }
            if (key == "--json") continue;
            key.erase(0, 2);
            if (flags.contains(key)) throw Usage("Duplicate option --" + key);
            if (key == "copy" || key == "debug" || key == "help" || key == "ids" || key == "2d") flags[key] = "true";
            else {
                if (++i == args.size() || args[i].starts_with("--")) throw Usage("Missing value after --" + key);
                flags[key] = args[i];
            }
        }
    }
    std::string get(const std::string& flag, std::string fallback = {}) const {
        return flags.contains(flag) ? flags.at(flag) : fallback;
    }
    std::string arg(size_t i) const { return i < positional.size() ? positional[i] : ""; }
    void require(size_t min, size_t max, std::set<std::string> allowed = {}) const {
        if (positional.size() < min || positional.size() > max)
            throw Usage("Wrong number of arguments for " + arg(0) + ". Run vke --help");
        for (const auto& [key, _] : flags)
            if (key != "project" && !allowed.contains(key)) throw Usage("Unexpected --" + key + " for " + arg(0));
    }
    double number(const std::string& flag, double lo, double hi) const {
        const auto text = get(flag);
        char* rest = nullptr;
        const double n = std::strtod(text.c_str(), &rest);
        if (text.empty() || *rest || !std::isfinite(n) || n < lo || n > hi)
            throw Usage("Invalid --" + flag + " value " + text);
        return n;
    }
};

json read(const fs::path& file) {
    std::string text;
    if (!vke::readFile(file, text)) throw std::runtime_error("Cannot read " + file.string());
    try { return json::parse(text); }
    catch (const json::exception& e) { throw std::runtime_error(file.string() + " " + e.what()); }
}

json docs(const std::string& topic) {
    const fs::path folder = fs::path(VKE_DOCS_DIR) / "topics";
    if (topic.empty()) {
        std::string list;
        for (const auto& name : Project::docTopics(folder)) {
            std::string text;
            vke::readFile(folder / (name + ".md"), text);
            list += name + std::string(name.size() < 12 ? 12 - name.size() : 1, ' ') + text.substr(0, text.find('\n') + 1);
        }
        return {{"topics", Project::docTopics(folder)}, {"text", list}};
    }
    std::string text;
    if (topic.find('/') != std::string::npos || !vke::readFile(folder / (topic + ".md"), text))
        throw Usage("Unknown topic " + topic + ". Run vke docs");
    if (topic == "input") {
        std::string all;
        for (const auto& name : vke::Input::bindings()) all += (all.empty() ? "" : ", ") + name;
        text += "\nAll bindings: " + all + "\n";
    }
    return {{"topic", topic}, {"text", text}};
}

// "Player", an id, or a place as "1,2,3".
json subject(const std::string& word) {
    float v[3];
    int used = 0;
    if (std::sscanf(word.c_str(), "%f,%f,%f%n", v, v + 1, v + 2, &used) == 3 && size_t(used) == word.size())
        return json::array({v[0], v[1], v[2]});
    return word;
}

// Reads the scene file. With a time, plays the game until then first.
json askScene(const fs::path& root, const Options& op, json question, double timeout) {
    if (op.flags.contains("at")) {
        json request{{"mode", "ask"}, {"question", question}, {"duration", op.number("at", 0, 3600)}};
        if (op.flags.contains("scene")) request["scene"] = op.get("scene");
        auto compiled = build(root, false, timeout);
        if (!compiled.at("ok")) return compiled;
        if (compiled.contains("library")) request["library"] = compiled.at("library");
        return vke::runGame(root, request, timeout);
    }
    Project project;
    std::string error;
    if (!Project::load(root, project, error)) throw std::runtime_error(error);
    vke::Scene scene;
    scene.is2D = project.is2D;
    vke::SceneSerializer io(scene, root);
    const auto file = op.get("scene", project.mainScene);
    if (!io.loadFromFile(root / file, error)) throw std::runtime_error(file + ": " + error);
    question["gravity"] = glm::length(project.gravity);
    return vke::ask(scene, question);
}

json projectTest(const fs::path& root, double timeout) {
    return test(root, "", json::object(), timeout);
}

json run(const Options& op, const fs::path& dir) {
    const auto command = op.arg(0), sub = op.arg(1);
    const auto root = fs::absolute(dir / op.get("project", ".")).lexically_normal();
    const auto seconds = op.flags.contains("timeout") ? op.number("timeout", .05, 3600) : 15.;
    if (command.empty() || command == "help" || command == "-h" || op.flags.contains("help")) return {{"text", usage}};
    if (command == "docs") { op.require(1, 2); return docs(sub); }
    if (command == "new") {
        op.require(2, 2, {"template", "name", "2d"});
        if (op.flags.contains("2d") && op.flags.contains("template"))
            throw Usage("Choose either --2d for an empty 2D project or --template NAME");
        auto path = fs::absolute(dir / sub).lexically_normal();
        if (path.filename().empty()) path = path.parent_path();
        const auto selected = op.get("template", op.flags.contains("2d") ? "empty2d" : "pickup");
        bool valid = false;
        json templates = json::array();
        for (const auto& t : Project::listTemplates(VKE_EDITOR_TEMPLATE_DIR)) {
            templates.push_back(t.dir.filename().string());
            if (t.dir.filename() == selected) valid = true;
        }
        if (!valid) return {{"ok", false}, {"exit", 2}, {"error", "Unknown template " + selected}, {"templates", templates}};
        std::string error;
        if (!Project::scaffold(path, op.get("name", path.filename().string()), fs::path(VKE_EDITOR_TEMPLATE_DIR) / selected, error))
            throw std::runtime_error(error);
        return {{"project", path.string()}, {"template", selected}};
    }
    const bool project = fs::is_regular_file(root / "project.json");
    if (command == "schema") {
        op.require(1, 2, {"timeout"});
        if (sub == "timeline") {
            return {{"name", sub}, {"schema", {
                {"description", "An input file for play or shot. Use an array of events or an object with events, duration, scene and seed."},
                {"events", {{"type", "array"}, {"description", "Each event has at (seconds) and one operation. Equal times keep file order."},
                    {"fields", {
                        {"at", {{"type", "number"}, {"unit", "s"}, {"min", 0}, {"max", 3600}}},
                        {"press", {{"type", "string"}}}, {"hold", {{"type", "string"}}}, {"release", {{"type", "string"}}},
                        {"value", {{"type", "number"}, {"min", -1}, {"max", 1}}},
                        {"moveMouse", {{"type", "vec2"}, {"unit", "px"}, {"description", "Relative motion [right, down] on the next step."}}},
                        {"shot", {{"type", "string"}}}
                    }}}}
            }}};
        }
        if (sub == "entity") return {{"name", sub}, {"schema", {{"description", "What every entity has beside its components."},
                                                                  {"fields", vke::entitySchema()}}}};
        const auto& components = vke::componentSchema();
        if (components.contains(sub)) return {{"name", sub}, {"schema", components.at(sub)}};
        auto scripts = json::object();
        if (project) {
            auto result = build(root, false, seconds);
            if (!result.at("ok")) return result;
            scripts = result.at("scripts");
        }
        if (sub.empty()) return {{"entity", vke::entitySchema()}, {"components", components}, {"scripts", scripts}};
        if (scripts.contains(sub)) return {{"name", sub}, {"schema", scripts.at(sub)}};
        throw Usage("Unknown component or script " + sub);
    }
    const std::set<std::string> operations{"ask","level","check","build","test","play","shot","bench","status","lock","unlock",
                                           "note","art","scene","task","package"};
    if (!operations.contains(command)) throw Usage("Unknown command " + command + ". Run vke --help");
    if (!project) throw std::runtime_error("Cannot find project.json in " + root.string() + ". Use --project DIR");
    if (command == "check" || command == "build") {
        op.require(1, 1, {"timeout"});
        auto result = build(root, command == "check", seconds, true);
        result.erase("scripts");
        return result;
    }
    if (command == "ask") {
        op.require(2, 4, {"scene", "at", "timeout"});
        json question{{"ask", sub}};
        if (sub == "distance") { op.require(4, 4, {"scene", "at", "timeout"}); question["entities"] = {op.arg(2), op.arg(3)}; }
        else if (sub == "size" || sub == "below") { op.require(3, 3, {"scene", "at", "timeout"}); question["entity"] = subject(op.arg(2)); }
        else if (sub != "visible") throw Usage("Ask for distance, size, below or visible");
        else if (!op.arg(2).empty()) question["entity"] = subject(op.arg(2));
        return askScene(root, op, question, seconds);
    }
    if (command == "level") {
        op.require(1, 1, {"scene", "at", "timeout", "player", "speed", "jump"});
        json question{{"ask", "level"}};
        if (op.flags.contains("player")) question["player"] = op.get("player");
        if (op.flags.contains("speed")) question["speed"] = op.number("speed", .1, 1000);
        if (op.flags.contains("jump")) question["jump"] = op.number("jump", 0, 100);
        return askScene(root, op, question, seconds);
    }
    if (command == "task") {
        if (sub == "begin") { op.require(3, 3, {"copy"}); return vke::tasks::begin(root, op.arg(2), op.flags.contains("copy")); }
        if (sub == "list") { op.require(2, 2); return vke::tasks::list(root); }
        if (sub == "undo") { op.require(2, 3); return vke::tasks::undo(root, op.arg(2)); }
        if (sub != "end") throw Usage("Choose task begin, end, list or undo");
        op.require(2, 2, {"timeout"});
        return vke::tasks::end(root, [&](const auto& copy) { return projectTest(copy, seconds); });
    }
    if (command == "status") { op.require(1, 1); return vke::tasks::status(root); }
    if (command == "art") {
        op.require(2, 2, {"timeout"});
        if (sub != "check") throw Usage("Use vke art check");
        return vke::runGame(root, {{"mode","art"}}, seconds);
    }
    if (command == "package") {
        op.require(1, 2, {"out"});
        const auto result = packageProject(root, op.flags.contains("out") ? dir / op.get("out") :
                                          sub.empty() ? root / "build" : dir / sub);
        return {{"ok", result.ok}, {"folder", result.folder.string()}, {"archive", result.archive.string()},
                {"messages", result.messages}, {"compiler", result.compilerOutput}};
    }
    if (command == "scene" || command == "note" || command == "lock" || command == "unlock") {
        auto scene = op.get("scene");
        if (scene.empty()) scene = read(root / "project.json").value("mainScene", "scenes/main.scene");
        if (command == "scene") {
            if (sub == "list") { op.require(2, 2, {"scene"}); return vke::sceneQuery(root, scene); }
            if (sub == "get") {
                op.require(2, SIZE_MAX, {"scene","entity"});
                json selectors = json::array();
                for (size_t i = 2; i < op.positional.size(); ++i) selectors.push_back(op.arg(i));
                if (op.flags.contains("entity")) selectors.push_back(op.get("entity"));
                return vke::sceneQuery(root, scene, selectors);
            }
            if (sub != "edit") throw Usage("Choose scene list, get or edit");
            op.require(2, 3, {"scene", "file", "timeout"});
            if (op.flags.contains("file") == !op.arg(2).empty()) throw Usage("Supply an edit array or --file edits.json");
            auto edits = op.flags.contains("file") ? read(dir / op.get("file")) : json::parse(op.arg(2));
            if (edits.is_object()) edits = json::array({edits});
            // Scenes can be edited while the scripts are being worked on.
            const auto b = build(root, false, seconds);
            const bool compiled = b.at("ok");
            auto result = vke::sceneEdit(root, scene, edits, compiled ? b.at("scripts") : json(nullptr), vke::tasks::locks(root, scene));
            if (!compiled && result.at("ok"))
                result["diagnostics"].push_back({{"severity", "warning"}, {"code", "scripts-unchecked"}, {"file", scene},
                    {"message", "The edit is saved, but its script names and properties were not checked, because the scripts do not compile."},
                    {"suggestion", "Run vke build, then vke check."}});
            if (!result.at("ok")) result["message"] = "Nothing was changed.";
            return result;
        }
        if (command == "note" && sub == "remove") {
            op.require(3, 3);
            return vke::tasks::removeNote(root, op.arg(2));
        }
        op.require(2, 2, command == "note" ? std::set<std::string>{"scene","entity","position"} :
                                            std::set<std::string>{"scene"});
        auto id = command == "note" ? op.get("entity") : sub;
        if (!id.empty()) {
            auto selection = vke::sceneQuery(root, scene, json::array({id})).at("entities");
            if (selection.size() != 1) throw Usage("Expected exactly one entity");
            id = selection.at(0).at("id");
        }
        if (command == "note")
            return vke::tasks::note(root, scene, id, sub, op.flags.contains("position") ? json::parse(op.get("position")) : json(nullptr));
        return vke::tasks::setLock(root, scene, id, command == "lock");
    }
    json options{{"mode", command}, {"debug", op.flags.contains("debug")}};
    if (op.flags.contains("seed")) options["seed"] = uint32_t(op.number("seed", 0, UINT32_MAX));
    if (command == "test") {
        op.require(1, 2, {"timeout","seed","debug","delay","loss"});
        if (op.flags.contains("delay")) options["delay"] = op.number("delay", 0, 10000);
        if (op.flags.contains("loss")) options["loss"] = op.number("loss", 0, 100);
        return test(root, sub, options, seconds);
    }
    if (command == "bench") {
        op.require(1, 1, {"input","scene","seed","timeout","at","frames","width","height"});
        options["width"] = 1920, options["height"] = 1080;
        if (op.flags.contains("frames")) options["frames"] = int(op.number("frames", 1, 36000));
    } else {
        op.require(1, 1, {"input","scene","entity","debug","seed","timeout","duration","at","out","view","cut","ids",
                          "width","height","from","to","fov","frames","step"});
        const bool series = op.flags.contains("step") || op.flags.contains("frames");
        if (series) {
            if (!op.flags.contains("step") || !op.flags.contains("frames"))
                throw Usage("Use --frames and --step together with --from and --to");
            const double count = op.number("frames", 1, 1000);
            if (count != int(count)) throw Usage("--frames must be a whole number");
            options["frames"] = int(count);
        }
        if (series || op.flags.contains("from") || op.flags.contains("to") || op.flags.contains("fov")) {
            if (command != "shot" || op.flags.contains("view") || op.flags.contains("entity") || op.flags.contains("cut"))
                throw Usage("Use --from and --to with shot alone, without --entity, --view or --cut");
            for (const std::string key : {"from", "to", "step"}) {
                if (key == "step" && !series) continue;
                auto xyz = subject(op.get(key));
                if (!xyz.is_array() || !std::all_of(xyz.begin(), xyz.end(), [](const json& n) { return std::isfinite(n.get<float>()); }))
                    throw Usage("Expected three finite coordinates for --" + key + " x,y,z");
                if (key == "step") options["step"] = xyz;
                else options["camera"][key] = xyz;
            }
            if (options["camera"]["from"] == options["camera"]["to"]) throw Usage("--from and --to must differ");
            if (op.flags.contains("fov")) options["camera"]["fov"] = op.number("fov", 1, 179);
            if (read(root / "project.json").value("dimension", "3D") == "2D") throw Usage("Free cameras require a 3D project");
        }
    }
    if (op.flags.contains("input")) {
        auto timeline = read(dir / op.get("input"));
        if (timeline.is_array()) options["events"] = timeline;
        else if (timeline.is_object()) {
            for (auto& [key, value] : timeline.items()) {
                if (key != "events" && key != "duration" && key != "scene" && key != "seed")
                    throw Usage("Unknown input timeline field " + key);
                if (key != "seed" || !op.flags.contains("seed")) options[key] = value;
            }
        } else throw Usage("Expected a JSON timeline or array of events");
    }
    for (const auto& key : {"entity", "scene", "view"})
        if (op.flags.contains(key)) options[key] = op.get(key);
    if (op.flags.contains("ids")) options["ids"] = true;
    if (op.flags.contains("cut")) options["cut"] = op.get("cut") == "off" ? json(false) : json(op.number("cut", -1e6, 1e6));
    for (const auto& key : {"width", "height"})
        if (op.flags.contains(key)) options[key] = int(op.number(key, 64, 4096));
    for (const auto& key : {"duration", "at"})
        if (op.flags.contains(key)) options["duration"] = op.number(key, 0, 3600);
    if (op.flags.contains("out")) {
        if (command == "play") throw Usage("Use a shot event or vke shot --out FILE.png");
        options["out"] = fs::absolute(dir / op.get("out")).string();
    }
    if (command == "play" && !options.contains("duration") && !options.contains("events")) options["duration"] = 1.;
    auto compiled = build(root, false, seconds);
    if (!compiled.at("ok")) return compiled;
    if (compiled.contains("library")) options["library"] = compiled.at("library");
    auto result = vke::runGame(root, options, command == "bench" && !op.flags.contains("timeout") ? 120. : seconds);
    for (const auto& d : compiled["diagnostics"]) result["diagnostics"].push_back(d);
    // Whoever asks for a picture does not want every entity in numbers.
    if (command == "shot") result.erase("entities"), result.erase("events");
    return result;
}
} // namespace

json invoke(const std::vector<std::string>& args, fs::path directory) try {
    auto result = run(Options(args), directory);
    if (!result.contains("ok")) result["ok"] = true;
    if (!result.contains("exit")) result["exit"] = result.at("ok").get<bool>() ? 0 : 1;
    return result;
} catch (const Usage& e) {
    return {{"ok", false}, {"exit", 2}, {"error", e.what()}};
} catch (const std::exception& e) {
    return {{"ok", false}, {"exit", 1}, {"error", e.what()}};
}

std::string plain(const json& result) {
    std::ostringstream text;
    if (result.contains("text")) return result.at("text");
    if (result.contains("error")) text << result.at("error").get<std::string>() << "\n";
    if (result.contains("message")) text << result.at("message").get<std::string>() << "\n";
    if (result.contains("diagnostics")) for (const auto& d : result.at("diagnostics")) {
        text << d.value("severity", "error") << " " << d.value("file", "");
        if (d.contains("line")) text << ":" << d.at("line");
        if (d.contains("entity") && d["entity"].is_object()) text << " " << d["entity"].value("name", "");
        text << " " << d.value("path", "") << " " << d.value("message", "") << " " << d.value("suggestion", "") << "\n";
    }
    if (result.contains("skipped")) for (const auto& s : result.at("skipped")) text << "skipped " << s.get<std::string>() << "\n";
    if (result.contains("tests")) for (const auto& test : result.at("tests")) {
        text << (test.at("ok") ? "PASS " : "FAIL ") << test.at("name").get<std::string>()
             << " " << test.value("time", 0.) << "s " << test.value("error", "") << "\n";
        if (test.contains("warnings"))
            for (const auto& warning : test.at("warnings")) text << "  warning " << warning.get<std::string>() << "\n";
    }
    if (result.contains("pictures")) for (const auto& pic : result.at("pictures"))
        if (pic.contains("file")) {
            text << pic.at("file").get<std::string>() << "\n";
            if (pic.contains("entities")) for (const auto& e : pic.at("entities"))
                text << "  " << e.at("color").get<std::string>() << " " << e.at("name").get<std::string>()
                     << " " << e.at("pixels") << " pixels\n";
        }
    if (result.contains("task") && result.at("task").is_object()) {
        const auto& task = result.at("task");
        text << task.value("title", "") << ": " << task.at("files").size() << " files, " << task.at("entities").size() << " entities\n";
        size_t shown = 0;
        for (const auto& file : task.at("files"))
            if (++shown <= 20) text << "  " << file.get<std::string>() << "\n";
        if (shown > 20) text << "  and " << shown - 20 << " more, see --json\n";
    }
    if (result.contains("milliseconds")) {
        char line[160];
        std::snprintf(line, sizeof line, "%s, %dx%d, %s, %d frames from %.1f s\n", result.at("device").get<std::string>().c_str(),
                      result.at("width").get<int>(), result.at("height").get<int>(), result.at("scene").get<std::string>().c_str(),
                      result.at("frames").get<int>(), result.at("from").get<double>());
        text << line << "ms        median     99%   worst\n";
        for (const char* part : {"frame", "update", "draw", "gpu"}) {
            const auto& t = result.at("milliseconds").at(part);
            if (t.is_null()) continue;
            std::snprintf(line, sizeof line, "%-8s %7.2f %7.2f %7.2f\n", part, t.at("median").get<double>(), t.at("p99").get<double>(), t.at("worst").get<double>());
            text << line;
        }
        text << result.at("fps") << " fps. At most " << result.at("objects") << " objects in " << result.at("draws") << " draws, "
             << result.at("triangles") << " triangles\n";
    }
    if (result.contains("ticks") && result.contains("entities"))
        text << result.at("ticks") << " ticks, " << result.at("entities").size() << " entities, "
             << result.at("events").size() << " events, " << result.at("warnings").size() << " warnings\n";
    if (result.contains("warnings")) for (const auto& w : result.at("warnings")) text << w.get<std::string>() << "\n";
    if (!text.str().empty()) return text.str();
    if (result.contains("diagnostics") && !result.contains("entities") && !result.contains("pictures"))
        return result.at("ok") ? "OK" : "Failed";
    return result.dump(2);
}
} // namespace tools
