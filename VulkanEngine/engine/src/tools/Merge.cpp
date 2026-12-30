#include "vke/Tasks.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string_view>

namespace vke::tasks {
namespace {

// A missing member is distinct from an explicit JSON null (e.g. a prefab
// override that removes a component). Keep that distinction through the merge.
using Value = const Json*;
bool same(Value a, Value b) { return a == b || (a && b && *a == *b); }

Value child(Value parent, const std::string& name) {
    if (!parent || !parent->contains(name)) return nullptr;
    return &parent->at(name);
}

std::string escaped(const std::string& key) {
    std::string result;
    for (char c : key) {
        if (c == '~') result += "~0";
        else if (c == '/') result += "~1";
        else result += c;
    }
    return result;
}

using Index = std::map<std::string, Value>;

// Retain scene order because cameras, draw order and scripts can depend on it.
// If only one side reordered existing entities, follow that side.
struct Sequence {
    Index index;
    std::vector<std::string> order;

    bool read(Value array, const char* field) {
        if (!array) return true;
        if (!array->is_array()) return false;
        for (const auto& entry : *array) {
            Value key = child(&entry, field);
            if (!key || !key->is_string()) return false;
            const auto& id = key->get_ref<const std::string&>();
            if (id.empty() || !index.emplace(id, &entry).second) return false;
            order.push_back(id);
        }
        return true;
    }
    Value get(const std::string& id) const {
        auto it = index.find(id);
        return it == index.end() ? nullptr : it->second;
    }
};

struct Merger {
    std::set<std::string> locked;
    Json conflicts = Json::array();

    void report(const std::string& id, const std::string& path, const char* reason,
                Value base, Value local, Value incoming) {
        Json row{{"id", id}, {"path", path}, {"reason", reason}};
        auto include = [&](const char* key, Value value) {
            if (value) row[key] = *value;
            else row[std::string(key) + "Missing"] = true;
        };
        include("base", base);
        include("current", local);
        include("incoming", incoming);
        conflicts.push_back(std::move(row));
    }

    bool sequence(Json& out, Value base, Value local, Value incoming,
                  const std::string& id, const std::string& path, bool entities) {
        const char* key = entities ? "id" : "type";
        Sequence b, l, r;
        if (!b.read(base, key) || !l.read(local, key) || !r.read(incoming, key)) return false;
        auto common = [&](const Sequence& side) {
            auto order = side.order;
            std::erase_if(order, [&](const auto& k) { return !b.get(k) || !l.get(k) || !r.get(k); });
            return order;
        };
        const auto initial = common(b), current = common(l), other = common(r);
        if (current != initial && other != initial && current != other)
            report(id, path, "reordered on both sides", base, local, incoming);
        const bool remoteOrder = current == initial;
        auto order = remoteOrder ? r.order : l.order;
        const Sequence& extra = remoteOrder ? l : r;
        const Sequence& first = remoteOrder ? r : l;
        for (const auto& k : extra.order)
            if (!first.get(k)) order.push_back(k);

        out = Json::array();
        for (const auto& k : order) {
            Value before = b.get(k), here = l.get(k), there = r.get(k);
            if (entities && locked.contains(k) && !same(before, there)) {
                report(k, "", "locked entity changed on disk", before, here, there);
                if (here) out.push_back(*here);
                continue;
            }
            Json merged;
            if (field(merged, before, here, there, entities ? k : id,
                      entities ? "" : path + "/" + std::to_string(out.size()), entities))
                out.push_back(std::move(merged));
        }
        return true;
    }

    // Returns false if the member was deleted.
    bool field(Json& out, Value base, Value local, Value incoming, const std::string& id,
               const std::string& path, bool entity = false) {
        auto use = [&](Value value) {
            if (value) out = *value;
            return value != nullptr;
        };
        if (same(base, incoming) || same(local, incoming)) return use(local);
        // Even a clean editor needs to inspect changes to locked entities.
        const bool inspectLocks = !locked.empty() && id.empty() && (path.empty() || path == "/entities");
        if (!inspectLocks && same(base, local)) return use(incoming);
        if (local && incoming && local->is_object() && incoming->is_object() &&
            ((base && base->is_object()) || (!base && !entity))) {
            std::set<std::string> keys;
            for (auto object : {local, incoming})
                for (auto it = object->begin(); it != object->end(); ++it) keys.insert(it.key());
            out = Json::object();
            for (const auto& k : keys) {
                Json value;
                if (field(value, child(base, k), child(local, k), child(incoming, k), id, path + "/" + escaped(k)))
                    out[k] = std::move(value);
            }
            return true;
        }
        if (local && incoming && local->is_array() && incoming->is_array()) {
            const bool entities = path == "/entities";
            if ((entities || path.ends_with("/scripts")) && sequence(out, base, local, incoming, id, path, entities))
                return true;
            if (!entities && base && base->is_array() && base->size() == local->size() && base->size() == incoming->size()) {
                // Independent vector axes and fields on repeated script slots.
                out = Json::array();
                for (size_t i = 0; i < base->size(); ++i) {
                    Json value;
                    field(value, &base->at(i), &local->at(i), &incoming->at(i), id, path + "/" + std::to_string(i));
                    out.push_back(std::move(value));
                }
                return true;
            }
        }
        report(id, path, !local || !incoming ? "deleted and edited" : "changed on both sides", base, local, incoming);
        return use(local);
    }
};
} // namespace

Merge merge(const Json& base, const Json& local, const Json& incoming, const Json& lockedIds) {
    Merger merger;
    for (const auto& id : lockedIds)
        if (id.is_string()) merger.locked.insert(id.get<std::string>());
    Json document;
    merger.field(document, &base, &local, &incoming, "", "");
    return {std::move(document), std::move(merger.conflicts)};
}

} // namespace vke::tasks
