#include "Commands.hpp"
#include "Project.hpp"
#include <vke/ScriptHost.hpp>
#include <vke/GameProcess.hpp>
#include <vke/ProjectCheck.hpp>

#include <algorithm>
#include <regex>
#include <sstream>

namespace tools {
namespace {
void diagnostics(json& result, const fs::path& root, const std::string& output, const std::string& code, bool failed) {
    // Match compiler and glslangValidator output, including filenames with spaces.
    static const std::regex cpp(R"(^(.+?):([0-9]+)(?::([0-9]+))?: (fatal error|error|warning): (.*))");
    static const std::regex glsl(R"(^(ERROR|WARNING): (.*?):([0-9]+): *(.*))");
    auto& issues = result["diagnostics"];
    std::istringstream lines(output);
    bool sawError = false;
    for (std::string line; std::getline(lines, line);) {
        std::smatch m;
        bool shader = std::regex_match(line, m, glsl);
        if (!shader && !std::regex_match(line, m, cpp)) continue;
        fs::path file = m[shader ? 2 : 1].str();
        if (file.is_absolute()) file = file.lexically_relative(root);
        const bool error = shader ? m[1] == "ERROR" : m[4] != "warning";
        sawError |= error;
        json d{{"severity", error ? "error" : "warning"}, {"code", code}, {"file", file.generic_string()},
               {"line", std::stoi(m[shader ? 3 : 2])}, {"message", m[shader ? 4 : 5].str()},
               {"suggestion", "Correct the indicated line and run vke build."}};
        if (!shader && m[3].matched) d["column"] = std::stoi(m[3]);
        issues.push_back(std::move(d));
    }
    if (failed && !sawError) issues.push_back({{"severity", "error"}, {"code", code}, {"message", output}});
    if (failed) result["ok"] = false;
}

void processError(json& result, const json& worker) {
    result["ok"] = false;
    result["error"] = worker.value("error", "Game worker failed");
    result["exit"] = worker.value("exit", 1);
    if (!worker.contains("diagnostics"))
        result["diagnostics"].push_back({{"severity", "error"}, {"code", "script-load"}, {"message", result["error"]}});
    else for (const auto& issue : worker.at("diagnostics")) result["diagnostics"].push_back(issue);
}
} // namespace

json build(const fs::path& root, bool validate, double timeout, bool withTests) {
    json result{{"ok", true}, {"diagnostics", json::array()}};
    std::string shaderLog;
    bool shaders = buildShaders(root, shaderLog);
    diagnostics(result, root, shaderLog, "shader-compile", !shaders);
    const auto path = root / ".vke/scripts.so";
    const auto scripts = vke::ScriptHost::build(root, path, false);
    json classes = nullptr;
    if (scripts.empty) classes = json::object();
    else {
        diagnostics(result, root, scripts.log, "script-compile", !scripts.ok);
        if (scripts.ok) {
            result["library"] = path.string();
            auto worker = vke::runGame(root, {{"mode", "schema"}, {"library", path.string()}}, timeout);
            if (!worker.value("ok", false)) processError(result, worker);
            else classes = worker.at("scripts");
        }
    }
    if (withTests) {
        const auto tests = vke::ScriptHost::build(root, root / ".vke/tests.so", false, true);
        if (!tests.empty) diagnostics(result, root, tests.log, "test-compile", !tests.ok);
        result["hasTests"] = !tests.empty;
    }
    if (validate) {
        for (auto& d : vke::checkProject(root, classes)) {
            if (d.value("severity", "") == "error") result["ok"] = false;
            result["diagnostics"].push_back(d);
        }
    }
    result["scripts"] = std::move(classes);
    return result;
}

json test(const fs::path& root, const std::string& name, json options, double timeout) {
    auto state = build(root, true, timeout, true);
    if (!state.at("ok")) return state;
    json result{{"ok", true}, {"tests", json::array()}, {"pictures", json::array()}, {"diagnostics", state.at("diagnostics")}};
    json cases = json::array();
    if (state.at("hasTests")) {
        const auto list = vke::runGame(root, {{"mode", "tests"}}, timeout);
        if (!list.at("ok")) return list;
        cases = list.at("tests");
    }
    options["mode"] = "test";
    // The whole name, or else every test that has it as a part.
    const bool exact = std::any_of(cases.begin(), cases.end(), [&](const json& c) { return c.at("name") == name; });
    if (state.contains("library")) options["library"] = state.at("library");
    for (const auto& entry : cases) {
        const auto& title = entry.at("name").get_ref<const std::string&>();
        if (exact ? title != name : title.find(name) == std::string::npos) continue;
        options["name"] = entry.at("name");
        options["players"] = entry.at("players");
        auto info = entry.at("players") > 1 ? vke::runPlayers(root, options, timeout) : vke::runGame(root, options, timeout);
        info["name"] = entry.at("name");
        if (!info.value("ok", false)) {
            result["ok"] = false;
            result["exit"] = std::max(info.value("exit", 1), result.value("exit", 1));
        }
        if (info.contains("pictures"))
            for (const auto& image : info.at("pictures")) result["pictures"].push_back(image);
        result["tests"].push_back(std::move(info));
    }
    if (result["tests"].empty() && !name.empty()) {
        std::string known;
        for (const auto& entry : cases) known += (known.empty() ? "" : ", ") + entry.at("name").get<std::string>();
        return {{"ok", false}, {"error", "No test named " + name + (known.empty() ? "" : ". There are " + known)}};
    }
    if (result["tests"].empty()) result["message"] = "No project playtests in tests/";
    return result;
}
} // namespace tools
