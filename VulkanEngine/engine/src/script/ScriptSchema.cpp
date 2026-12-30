#include "vke/ScriptSchema.hpp"
#include "vke/ScriptHost.hpp"
#include "../serial/SceneJson.hpp"

#include <nlohmann/json.hpp>
#include <stdexcept>
#include <type_traits>

namespace vke {
using json = nlohmann::json;

json scriptValues(const ScriptSlot& slot) {
    json values = json::object();
    for (const auto& [key, value] : slot.props) {
        values[key] = std::visit([](const auto& v) -> json {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, glm::vec3>) return json::array({v.x, v.y, v.z});
            else if constexpr (std::is_same_v<T, EntityRef>) return {{"entity", scenejson::idText(v.uuid)}};
            else return v;
        }, value);
    }
    return values;
}

json scriptSchema(const ScriptHost& host) {
    static const char* names[] = {"float", "int", "bool", "vec3", "string", "entity"};
    json scripts = json::object();
    for (const ScriptClassDesc* cls : host.classes()) {
        if (scripts.contains(cls->name))
            throw std::runtime_error(std::string("Duplicate script class ") + cls->name);
        ScriptSlot slot;
        slot.type = cls->name;
        if (!host.completeProps(slot))
            throw std::runtime_error(std::string("The constructor of ") + cls->name + " failed");
        auto defaults = scriptValues(slot);
        json fields = json::object();
        for (size_t i = 0; i < cls->propCount; ++i) {
            const auto& prop = cls->props[i];
            if (fields.contains(prop.name))
                throw std::runtime_error(slot.type + " has duplicate property " + prop.name);
            fields[prop.name] = {{"type", names[static_cast<size_t>(prop.type)]},
                                 {"default", defaults.at(prop.name)}, {"sync", prop.sync},
                                 {"description", std::string(cls->name) + " property " + prop.name}};
        }
        scripts[cls->name] = {{"description", "C++ script"}, {"fields", fields},
                              {"file", cls->file}, {"line", cls->line}};
    }
    return scripts;
}
} // namespace vke
