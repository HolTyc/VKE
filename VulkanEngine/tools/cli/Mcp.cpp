#include "Commands.hpp"
#include <vke/File.hpp>
#include <iostream>
#include <map>
#include <sstream>

namespace tools {
namespace {
// One newline-delimited JSON-RPC endpoint. Map JSON fields to CLI arguments
// and use the exact same validation, permissions, transactions and exit codes.
struct Tool {
    std::string command, description, positional, flags;
};
const Tool catalog[] = {
    {"new", "Create a VKE project from a starter template or set 2d for an empty 2D scene", "dir!", "template name 2d"},
    {"check", "Validate the project, including assets and script types", "", "timeout"},
    {"build", "Compile scripts, playtests and project shaders", "", "timeout"},
    {"schema", "Describe component or script fields. entity gives what every entity has, timeline the events of play and shot", "name", ""},
    {"docs", "List topics or read a short engine topic", "topic", ""},
    {"scene list", "Outline entities in a scene", "", "scene"},
    {"scene get", "Read entities by names or hexadecimal IDs", "entities", "scene"},
    {"scene edit", "Atomically apply an array of entity edits", "changes!", "scene"},
    {"shot", "Capture a PNG of a scene or entity. ids gives each entity a flat color and lists them. Use from and to as x,y,z in 3D", "", "scene entity view cut from to fov frames step ids at width height input debug seed timeout"},
    {"ask distance", "Distance between two entities: centers, gap between the surfaces, direction, and what is between them", "entities!", "scene at timeout"},
    {"ask size", "Size, bounds and collider size of an entity with its children", "entity!", "scene at timeout"},
    {"ask below", "What is below an entity or a place 'x,y,z', and how far", "entity!", "scene at timeout"},
    {"ask visible", "What is visible from the camera, an entity or a place 'x,y,z', and what hides the rest", "entity", "scene at timeout"},
    {"level", "Find mistakes in a 3D level: floating or overlapping objects, places the player cannot reach, gaps that are too wide", "", "scene player speed jump at timeout"},
    {"play", "Play a JSON timeline and return events, state and pictures", "", "scene input duration debug seed timeout"},
    {"bench", "Measure how fast a scene runs from a moment on: milliseconds of processor and GPU, draws and triangles. Without a window", "", "scene at frames width height input seed timeout"},
    {"test", "Run project playtests", "name", "debug seed timeout delay loss"},
    {"task begin", "Begin an undoable group of file changes", "title!", "copy"},
    {"task end", "Close the group or validate and merge the current task copy", "", "timeout"},
    {"task list", "List change groups", "", ""},
    {"task undo", "Undo one group while preserving later changes", "id", ""},
    {"status", "Read editor selection, unsaved edits, conflicts, notes and locks", "", ""},
    {"lock", "Protect one entity from agent edits", "entity!", "scene"},
    {"unlock", "Release an edit lock", "entity!", "scene"},
    {"note", "Pin a note to an entity or a world-space position", "text!", "scene entity position"},
    {"note remove", "Remove a note by ID", "id!", ""},
    {"art check", "Compare original and redrawn sprites", "", ""},
    {"package", "Package a trusted project for Linux", "", "out"}
};

std::string base64(const std::string& data) {
    constexpr auto table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string code;
    code.reserve((data.size() + 2) / 3 * 4);
    unsigned bits = 0;
    int count = 0;
    for (unsigned char c : data) {
        bits = bits << 8 | c;
        count += 8;
        while (count >= 6) { count -= 6; code += table[(bits >> count) & 63]; }
    }
    if (count) code += table[(bits << (6 - count)) & 63];
    while (code.size() % 4) code += '=';
    return code;
}

std::string name(const Tool& tool) {
    std::string id = "vke_" + tool.command;
    std::replace(id.begin(), id.end(), ' ', '_');
    return id;
}

json schema(const Tool& tool) {
    json properties = json::object(), required = json::array();
    std::istringstream params(tool.positional + " " + tool.flags + " project");
    for (std::string key; params >> key;) {
        if (key.ends_with('!')) { key.pop_back(); required.push_back(key); }
        auto& property = properties[key];
        if (key == "changes" || key == "entities" || key == "position") {
            property = {{"type","array"}, {"items", {{"type", key == "changes" ? "object" :
                                                               key == "entities" ? "string" : "number"}}}};
        } else if (key == "debug" || key == "copy" || key == "ids" || key == "2d") property = {{"type","boolean"}};
        else if (key == "duration" || key == "at" || key == "timeout" || key == "delay" || key == "loss" ||
                 key == "fov" || key == "speed" || key == "jump")
            property = {{"type","number"}};
        else if (key == "width" || key == "height" || key == "seed" || key == "frames") property = {{"type","integer"}};
        else property = {{"type","string"}};
        if (key == "input") property["description"] = "Path to an input timeline JSON file. For mouse movement use {\"at\":0,\"moveMouse\":[dx,dy]} in events.";
    }
    return {{"type","object"}, {"properties", properties}, {"required", required}, {"additionalProperties",false}};
}

json call(const Tool& tool, const json& args, const fs::path& dir) {
    auto spec = schema(tool);
    if (!args.is_object()) throw Usage("Expected an object for arguments");
    for (const auto& k : spec.at("required"))
        if (!args.contains(k.get<std::string>())) throw Usage("Missing " + k.get<std::string>());
    for (const auto& [key, value] : args.items()) {
        if (!spec["properties"].contains(key)) throw Usage("Unknown argument " + key);
        const auto& type = spec["properties"][key]["type"];
        if ((type == "string" && !value.is_string()) || (type == "array" && !value.is_array()) ||
            (type == "integer" && !value.is_number_integer()) || (type == "number" && !value.is_number()) ||
            (type == "boolean" && !value.is_boolean())) throw Usage("Wrong type for " + key);
    }
    std::vector<std::string> words;
    std::istringstream cmd(tool.command), flags(tool.flags + " project");
    for (std::string word; cmd >> word;) words.push_back(word);
    for (std::string key; flags >> key;) {
        if (!args.contains(key)) continue;
        const auto& value = args.at(key);
        if (value == false) continue;
        words.push_back("--" + key);
        if (!value.is_boolean()) words.push_back(value.is_string() ? value.get<std::string>() : value.dump());
    }
    auto key = tool.positional;
    if (key.ends_with('!')) key.pop_back();
    if (!key.empty() && args.contains(key)) {
        const auto& value = args.at(key);
        words.push_back("--");
        if (key == "entities") {
            for (const auto& selector : value) words.push_back(selector.get<std::string>());
        } else words.push_back(value.is_string() ? value.get<std::string>() : value.dump());
    }
    auto result = invoke(words, dir);
    if (result.contains("task") && result["task"].is_object() && result["task"].value("entities", json::array()).size() > 50) {
        auto& entities = result["task"]["entities"];
        entities = {{"count", entities.size()}}; // a list this long only fills the agent's memory
    }
    json parts = json::array({{{"type","text"}, {"text", result.dump(-1, ' ', false, json::error_handler_t::replace)}}});
    if (result.contains("pictures")) {
        for (const auto& pic : result.at("pictures")) {
            if (!pic.contains("file")) continue;
            std::string image;
            if (vke::readFile(pic.at("file").get<std::string>(), image) && image.starts_with("\x89PNG\r\n\x1a\n"))
                parts.push_back({{"type","image"}, {"mimeType","image/png"}, {"data",base64(image)}});
        }
    }
    return {{"content", std::move(parts)}, {"structuredContent", result}, {"isError", !result.at("ok").get<bool>()}};
}

json dispatch(const json& input) {
    json response{{"jsonrpc","2.0"}, {"id", nullptr}};
    if (!input.is_object() || input.value("jsonrpc","") != "2.0" || !input.contains("method")) {
        response["error"] = {{"code",-32600},{"message","Invalid request"}};
        return response;
    }
    if (!input.contains("id")) return nullptr;
    response["id"] = input.at("id");
    return response;
}
} // namespace

int serve(const fs::path& dir) {
    std::string line;
    while (std::getline(std::cin, line)) {
        json reply{{"jsonrpc","2.0"}, {"id",nullptr}};
        try {
            auto msg = json::parse(line);
            reply = dispatch(msg);
            if (reply.is_null()) continue;
            if (!reply.contains("error")) {
                const auto method = msg.at("method").get<std::string>();
                const auto params = msg.value("params", json::object());
                if (method == "initialize") {
                    auto protocol = params.value("protocolVersion","2025-11-25");
                    if (protocol != "2024-11-05" && protocol != "2025-03-26" && protocol != "2025-06-18")
                        protocol = "2025-11-25";
                    reply["result"] = {{"protocolVersion", protocol}, {"capabilities", {{"tools", json::object()}}},
                                       {"serverInfo", {{"name","vke"}, {"version","1.0"}}}};
                } else if (method == "ping") reply["result"] = json::object();
                else if (method == "tools/list") {
                    auto& tools = reply["result"]["tools"] = json::array();
                    for (const auto& t : catalog)
                        tools.push_back({{"name", name(t)}, {"description", t.description}, {"inputSchema",schema(t)}});
                } else if (method == "tools/call") {
                    for (const auto& t : catalog) {
                        if (name(t) != params.at("name").get<std::string>()) continue;
                        reply["result"] = call(t, params.value("arguments", json::object()), dir);
                        break;
                    }
                    if (!reply.contains("result")) throw Usage("Unknown tool");
                } else reply["error"] = {{"code",-32601},{"message","Unknown method"}};
            }
        } catch (const json::parse_error& e) {
            reply["error"] = {{"code",-32700},{"message", e.what()}};
        } catch (const std::exception& e) {
            reply["error"] = {{"code",-32602},{"message", e.what()}};
        }
        std::cout << reply.dump(-1, ' ', false, json::error_handler_t::replace) << '\n' << std::flush;
    }
    return 0;
}
} // namespace tools
