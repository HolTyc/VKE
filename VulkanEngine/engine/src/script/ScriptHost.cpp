#include "vke/ScriptHost.hpp"

#include "vke/Paths.hpp"
#include "vke/GameProcess.hpp"
#include <nlohmann/json.hpp>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include "vke/File.hpp"

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <span>
#include <sstream>
#include <thread>
#include <utility>

namespace vke {

namespace fs = std::filesystem;

namespace {

std::string shellQuoted(const fs::path& p) {
    std::string out = "'";
    for (char c : p.string()) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

std::string includeFlags() {
    std::string flags = " -I" + shellQuoted(buildPaths().engineInclude);
    // A ':'-separated list that may contain CMake generator expressions.
    std::istringstream dirs(buildPaths().glmInclude);
    for (std::string dir; std::getline(dirs, dir, ':');)
        if (!dir.empty() && dir.find('$') == std::string::npos) flags += " -I" + shellQuoted(dir);
    return flags;
}

// What went wrong, or "" if nothing did.
template <class F>
std::string attempt(F&& run) {
    try {
        run();
        return {};
    } catch (const std::exception& e) {
        return *e.what() ? e.what() : "unknown exception";
    } catch (...) {
        return "unknown exception";
    }
}

// Every hook runs through here. An exception stops only this script and is
// reported with the place it came from.
template <class F>
void call(Entity& entity, ScriptComponent& scripts, size_t slot, const char* hook, F&& run) {
    // From the library, since the hook may destroy or move the slot.
    const char* type = scripts.slots[slot].desc->name;
    detail::ScriptCall context(type, hook, &entity);
    const std::string problem = attempt([&] { run(*scripts.slots[slot].instance); });
    if (problem.empty()) return;
    scripts.slots[slot].failed = true;
    detail::reportError(std::string(type) + "." + hook + " on " + entity.name + " failed: " + problem +
                        ". The script is stopped.", &entity);
}

bool construct(ScriptSlot& slot, const ScriptClassDesc* desc, const Entity* entity) {
    detail::ScriptCall context(desc->name, "constructor", entity, desc->file, desc->line);
    const std::string problem = attempt([&] {
        slot.instance = std::unique_ptr<Script, ScriptDeleter>(desc->create(), ScriptDeleter{desc->destroy});
        slot.desc = desc;
    });
    if (problem.empty()) return true;
    detail::reportError(std::string("The constructor of ") + desc->name + (entity ? " on " + entity->name : "") +
                        " failed: " + problem, entity);
    return false;
}

bool isSource(const fs::path& p) { return p.extension() == ".cpp"; }
bool isHeader(const fs::path& p) { return p.extension() == ".hpp" || p.extension() == ".h" || p.extension() == ".inl"; }

std::vector<fs::path> scriptFiles(const fs::path& project, bool headers, bool tests = false) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(project / (tests ? "tests" : "scripts"), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && (isSource(it->path()) || (headers && isHeader(it->path()))))
            files.push_back(it->path());
    std::sort(files.begin(), files.end());
    return files;
}

bool runCommand(const std::string& command, std::string& output) {
    // Diagnostics are parsed later, so keep them in English.
    FILE* pipe = popen(("LC_ALL=C " + command + " 2>&1").c_str(), "r");
    if (!pipe) {
        output += "cannot run the compiler\n";
        return false;
    }
    std::array<char, 1024> buf;
    while (fgets(buf.data(), buf.size(), pipe)) output += buf.data();
    return pclose(pipe) == 0;
}

// Whether an object file is newer than everything it was made from. g++ -MMD
// writes the list as a Makefile rule.
bool upToDate(const fs::path& object, const fs::path& dependencies) {
    std::error_code ec;
    const auto built = fs::last_write_time(object, ec);
    std::string text;
    if (ec || !readFile(dependencies, text)) return false;
    std::string name;
    const size_t start = text.find(": ");
    if (start == std::string::npos) return false;
    for (size_t i = start + 2; i <= text.size(); ++i) {
        const char c = i < text.size() ? text[i] : '\n';
        if (c == '\\' && i + 1 < text.size()) {
            if (text[i + 1] != '\n') name += text[i + 1]; // an escaped space
            ++i;
        } else if (c == '$' && i + 1 < text.size() && text[i + 1] == '$') {
            name += '$';
            ++i;
        } else if (c == ' ' || c == '\n') {
            if (!name.empty()) {
                const auto changed = fs::last_write_time(name, ec);
                if (ec || changed > built) return false;
            }
            name.clear();
        } else
            name += c;
    }
    return true;
}

} // namespace

ScriptHost::~ScriptHost() {
    if (build_.valid()) build_.wait();
    close(library_);
}

void ScriptHost::setProjectDir(const fs::path& dir) {
    if (build_.valid()) build_.wait();
    build_ = {};
    buildAgain_ = false;
    projectDir_ = dir;
}

ScriptHost::Build ScriptHost::build(const fs::path& project, const fs::path& library, bool release, bool tests) {
    const auto begin = std::chrono::steady_clock::now();
    Build result;
    const auto directory = project / (tests ? "tests" : "scripts");
    const auto sources = scriptFiles(project, false, tests);
    if (sources.empty()) {
        result.empty = true;
        result.log = "no .cpp files in " + directory.string();
        return result;
    }
    const std::string flags = "-std=c++20 -fPIC" + std::string(release ? " -O2" : " -Og -g -fno-omit-frame-pointer") + includeFlags() +
                              " -DGLM_FORCE_RADIANS -DGLM_FORCE_DEPTH_ZERO_TO_ONE" +
                              (tests ? " -DVKE_TEST_BUILD" : " -DVKE_SCRIPT_BUILD") +
                              // Otherwise two versions of the library share their
                              // classes, and the old one can never be closed.
                              " -fno-gnu-unique -Wall -Wno-invalid-offsetof -fdiagnostics-color=never";
    const fs::path objects = project / ".vke" / (tests ? "obj-tests" : release ? "obj-release" : "obj");
    std::error_code ec;
    fs::create_directories(objects.parent_path(), ec);
    // CLI, editor, MCP and playtests may request the same incremental build.
    // Lock the cache outside it so resetting compiler flags never drops the lock.
    struct Lock {
        int fd;
        ~Lock() { if (fd >= 0) ::close(fd); }
    } lock{::open((objects.string() + ".lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600)};
    if (lock.fd < 0 || ::flock(lock.fd, LOCK_EX) != 0) {
        result.log = "Cannot lock script build cache at " + objects.string();
        return result;
    }
    fs::create_directories(objects, ec);
    // Objects remember where their sources are, so a copied project starts anew.
    const std::string made = flags + "\n" + fs::absolute(project).string();
    std::string before, error;
    if (!readFile(objects / "flags", before) || before != made) {
        fs::remove_all(objects, ec);
        fs::create_directories(objects, ec);
        writeFileAtomic(objects / "flags", made, error);
    }

    struct Unit {
        fs::path source, object;
        std::string log;
        bool ok = true;
    };
    std::vector<Unit> units;
    std::string link = "g++ -shared" + std::string(release ? " -s" : "");
    for (const auto& source : sources) {
        std::string name = source.lexically_relative(directory).generic_string();
        for (size_t at; (at = name.find('/')) != std::string::npos;) name.replace(at, 1, "%2F");
        units.push_back({source, objects / (name + ".o"), {}, true});
        link += " " + shellQuoted(units.back().object);
    }
    std::atomic<size_t> next = 0;
    auto work = [&] {
        for (size_t i; (i = next++) < units.size();) {
            Unit& unit = units[i];
            fs::path dependencies = unit.object;
            dependencies += ".d";
            if (upToDate(unit.object, dependencies)) continue;
            // An edit during the compilation has to count as newer.
            const auto started = fs::file_time_type::clock::now();
            std::error_code ignored;
            fs::remove(unit.object, ignored);
            unit.ok = runCommand("g++ " + flags + " -MMD -MF " + shellQuoted(dependencies) + " -c " + shellQuoted(unit.source) +
                                     " -o " + shellQuoted(unit.object), unit.log);
            if (unit.ok) fs::last_write_time(unit.object, started, ignored);
        }
    };
    std::vector<std::thread> threads;
    const size_t count = std::min<size_t>({units.size(), std::max(1u, std::thread::hardware_concurrency() / 2), 8});
    for (size_t i = 1; i < count; ++i) threads.emplace_back(work);
    work();
    for (auto& thread : threads) thread.join();

    result.ok = true;
    for (const Unit& unit : units) {
        result.ok &= unit.ok;
        result.log += unit.log;
    }
    if (result.ok) {
        fs::path fresh = library;
        fresh += ".new";
        result.ok = runCommand(link + " -o " + shellQuoted(fresh), result.log);
        if (result.ok) fs::rename(fresh, library, ec);
        if (ec) {
            result.ok = false;
            result.log += "cannot write " + library.string() + ": " + ec.message() + "\n";
        }
    }
    result.seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - begin).count();
    return result;
}

bool ScriptHost::compile(std::string& log) {
    const Build result = build(projectDir_, projectDir_ / ".vke" / "scripts.so", false);
    log = result.log;
    return result.ok;
}

void ScriptHost::startBuild() {
    if (build_.valid()) {
        buildAgain_ = true;
        return;
    }
    build_ = std::async(std::launch::async, [project = projectDir_] {
        return build(project, project / ".vke" / "scripts.so", false);
    });
}

std::optional<ScriptHost::Build> ScriptHost::finishedBuild() {
    if (!build_.valid() || build_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
    Build result = build_.get();
    if (!std::exchange(buildAgain_, false)) return result;
    startBuild(); // the sources changed in the meantime
    return std::nullopt;
}

size_t ScriptHost::sourceStamp() const {
    size_t stamp = 0;
    std::error_code ec;
    for (const auto& file : scriptFiles(projectDir_, true)) {
        const size_t time = static_cast<size_t>(fs::last_write_time(file, ec).time_since_epoch().count());
        for (size_t part : {std::hash<std::string>()(file.string()), time})
            stamp ^= part + 0x9e3779b97f4a7c15 + (stamp << 6) + (stamp >> 2);
    }
    return stamp;
}

bool ScriptHost::open(const fs::path& path, Library& out, std::string& log) {
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        log = std::string("dlopen failed: ") + dlerror();
        return false;
    }
    using GetRegistryFn = const ScriptRegistry* (*)();
    const auto getRegistry = reinterpret_cast<GetRegistryFn>(dlsym(handle, "vkeGetScriptRegistry"));
    const ScriptRegistry* registry = getRegistry ? getRegistry() : nullptr;
    if (!registry)
        log = "the library has no VKE_SCRIPT classes";
    else if (registry->abi != VKE_SCRIPT_ABI)
        log = "script ABI mismatch (library " + std::to_string(registry->abi) + ", engine " +
              std::to_string(VKE_SCRIPT_ABI) + "), rebuild against current headers";
    else {
        detail::registerLibrary(path, reinterpret_cast<const void*>(getRegistry));
        out.handle = handle;
        out.registry = registry;
        return true;
    }
    dlclose(handle);
    return false;
}

void ScriptHost::close(Library& library) {
    if (library.handle) dlclose(library.handle);
    std::error_code ec;
    if (!library.copy.empty()) fs::remove(library.copy, ec);
    library = {};
}

bool ScriptHost::openCopy(Library& out, std::string& log) {
    // dlopen caches by path, so every version needs a file of its own.
    const fs::path source = projectDir_ / ".vke" / "scripts.so";
    static std::atomic_uint generation = 0;
    const fs::path copy = projectDir_ / ".vke" / ("scripts.gen" + std::to_string(getpid()) +
                                                   "." + std::to_string(generation++) + ".so");
    std::error_code ec;
    fs::copy_file(source, copy, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        log = "cannot copy " + source.string() + ": " + ec.message();
        return false;
    }
    if (app_) {
        // Test the exact generation we're about to load, before closing a
        // working generation. No project code has run in this process yet.
        auto result = runGame(projectDir_, {{"mode", "probe"}, {"library", fs::absolute(copy).string()}}, 8);
        if (!result.value("ok", false)) {
            log = result.value("error", "Script trial failed");
            fs::remove(copy, ec);
            return false;
        }
    }
    if (!open(copy, out, log)) {
        fs::remove(copy, ec);
        return false;
    }
    out.copy = copy;
    return true;
}

bool ScriptHost::load(std::string& log) {
    Library next;
    if (!openCopy(next, log)) return false;
    close(library_);
    library_ = std::move(next);
    return true;
}

bool ScriptHost::loadLibrary(const fs::path& path, std::string& log) {
    Library next;
    if (!open(path, next, log)) return false;
    close(library_);
    library_ = std::move(next);
    return true;
}

void ScriptHost::unload(Scene& scene) {
    scene.forAll<ScriptComponent>([](Entity&, ScriptComponent& sc) {
        sc.host_ = nullptr;
        for (auto& slot : sc.slots)
            slot.destroyInstance(); // ScriptDeleter calls into the still-open library
    });
    close(library_);
}

bool ScriptHost::swap(Scene& scene, std::string& log) {
    Library next;
    if (!openCopy(next, log)) return false;
    scene.forAll<ScriptComponent>([this](Entity&, ScriptComponent& sc) {
        for (auto& slot : sc.slots) captureProps(slot);
    });
    unload(scene);
    library_ = std::move(next);
    instantiate(scene);
    return true;
}

bool ScriptHost::reload(Scene& scene, std::string& log) {
    if (!compile(log)) return false;
    std::string problem;
    if (swap(scene, problem)) return true;
    log += (log.empty() ? "" : "\n") + problem;
    return false;
}

void ScriptHost::instantiate(Scene& scene) {
    scene_ = &scene;
    scene.forAll<ScriptComponent>([this, &scene](Entity& e, ScriptComponent& sc) {
        for (auto& slot : sc.slots)
            if (!slot.instance) instantiateSlot(e, slot);
    });
}

void ScriptHost::instantiateSlot(Entity& entity, ScriptSlot& slot) {
    const ScriptClassDesc* desc = findClass(slot.type);
    if (!desc) return; // missing class: slot keeps its data, Inspector shows it

    if (!construct(slot, desc, &entity)) {
        slot.failed = true;
        return;
    }
    slot.instance->_bind(app_, scene_, &entity);
    if (auto* scripts = entity.get<ScriptComponent>()) scripts->host_ = this;
    slot.started = false;
    applyProps(slot);
}

Script* ScriptComponent::find(Entity& entity, const char* type) {
    for (auto& slot : slots) {
        if (slot.type != type || slot.failed) continue;
        // A newly spawned prefab can still have pending properties. Apply
        // them on first access, leaving onStart to the normal hook dispatch.
        if (!slot.instance && host_) host_->instantiateSlot(entity, slot);
        if (slot.instance) return slot.instance.get();
    }
    return nullptr;
}

void ScriptSlot::destroyInstance() {
    if (instance && started) {
        const Entity& entity = instance->entity();
        detail::ScriptCall context(desc->name, "onDestroy", &entity);
        const std::string problem = attempt([&] { instance->onDestroy(); });
        if (!problem.empty()) detail::reportError(type + ".onDestroy on " + entity.name + " failed: " + problem, &entity);
    }
    instance.reset();
    desc = nullptr;
    started = failed = false;
}

void ScriptHost::start(Scene& scene) {
    scene_ = &scene;
    scene.forEach<ScriptComponent>([this](Entity& e, ScriptComponent& sc) {
        for (size_t i = 0; i < sc.slots.size() && e.active(); ++i) ready(e, sc, i);
    });
}

bool ScriptHost::created(Entity& entity, ScriptComponent& scripts, size_t slot) {
    if (scripts.slots[slot].failed) return false;
    if (!scripts.slots[slot].instance) instantiateSlot(entity, scripts.slots[slot]);
    return scripts.slots[slot].instance != nullptr;
}

bool ScriptHost::ready(Entity& entity, ScriptComponent& scripts, size_t slot) {
    if (!created(entity, scripts, slot)) return false;
    if (!scripts.slots[slot].started) {
        scripts.slots[slot].started = true;
        call(entity, scripts, slot, "onStart", [](Script& s) { s.onStart(); });
    }
    return !scripts.slots[slot].failed;
}

void ScriptHost::fixedUpdate(Scene& scene, float dt) {
    scene.forEach<ScriptComponent>([this, dt](Entity& e, ScriptComponent& sc) {
        for (size_t i = 0; i < sc.slots.size() && e.active(); ++i) // any hook may switch its entity off
            if (ready(e, sc, i) && e.active()) call(e, sc, i, "onFixedUpdate", [dt](Script& s) { s.onFixedUpdate(dt); });
    });
}

void ScriptHost::update(Scene& scene, float dt, float real, bool paused) {
    scene.forEach<ScriptComponent>([&](Entity& e, ScriptComponent& sc) {
        for (size_t i = 0; i < sc.slots.size() && e.active(); ++i) {
            if (!created(e, sc, i)) continue;
            bool goesOn = false;
            call(e, sc, i, "realTime", [&goesOn](Script& s) { goesOn = s.realTime(); });
            if ((paused && !goesOn) || !ready(e, sc, i) || !e.active()) continue;
            const float passed = goesOn ? real : dt;
            call(e, sc, i, "onUpdate", [passed](Script& s) { s.onUpdate(passed); });
        }
    });
}

template <class F>
void ScriptHost::notify(uint64_t id, const char* hook, F&& run) {
    const auto alive = scene_->keepAlive(); // a script may destroy its entity
    for (size_t i = 0;; ++i) {
        Entity* e = scene_->findByUuid(id);
        auto* sc = e ? e->get<ScriptComponent>() : nullptr;
        if (!sc || i >= sc->slots.size()) return;
        if (ready(*e, *sc, i)) call(*e, *sc, i, hook, run);
    }
}

void ScriptHost::teleported(Entity& self, Entity& entry, Entity& exit) {
    notify(self.uuid(), "onTeleport", [&](Script& s) { s.onTeleport(entry, exit); });
}

void ScriptHost::request(Entity& self, uint8_t player, const std::string& what) {
    notify(self.uuid(), "onRequest", [&](Script& s) { s.onRequest(player, what); });
}

void ScriptHost::contact(Entity& self, Entity& other, ContactEvent::Type type, const glm::vec3& normal, float speed) {
    Scene& scene = *scene_;
    const auto alive = scene.keepAlive();
    std::vector<uint64_t> receivers{self.uuid()};
    for (const Entity* e = &self; e; e = e->parent())
        if (e->has<RigidBodyComponent>()) {
            if (e != &self) receivers.push_back(e->uuid());
            break;
        }
    const uint64_t with = other.uuid();
    for (uint64_t id : receivers) {
        for (size_t i = 0;; ++i) {
            // Any callback may destroy either side.
            Entity* e = scene.findByUuid(id);
            Entity* partner = scene.findByUuid(with);
            auto* sc = e ? e->get<ScriptComponent>() : nullptr;
            if (!partner || !sc || i >= sc->slots.size()) break;
            if (!ready(*e, *sc, i)) continue;
            switch (type) {
                case ContactEvent::Type::CollisionEnter: call(*e, *sc, i, "onCollisionEnter", [&](Script& s) { s.onCollisionEnter({*partner, normal, speed}); }); break;
                case ContactEvent::Type::CollisionExit: call(*e, *sc, i, "onCollisionExit", [&](Script& s) { s.onCollisionExit(*partner); }); break;
                case ContactEvent::Type::TriggerEnter: call(*e, *sc, i, "onTriggerEnter", [&](Script& s) { s.onTriggerEnter(*partner); }); break;
                case ContactEvent::Type::TriggerExit: call(*e, *sc, i, "onTriggerExit", [&](Script& s) { s.onTriggerExit(*partner); }); break;
            }
        }
    }
}

PropValue ScriptHost::read(const Script& instance, const PropDesc& prop) {
    const char* mem = reinterpret_cast<const char*>(&instance) + prop.offset;
    switch (prop.type) {
        case PropType::Float:  return *reinterpret_cast<const float*>(mem);
        case PropType::Int:    return *reinterpret_cast<const int*>(mem);
        case PropType::Bool:   return *reinterpret_cast<const bool*>(mem);
        case PropType::Vec3:   return *reinterpret_cast<const glm::vec3*>(mem);
        case PropType::String: return *reinterpret_cast<const std::string*>(mem);
        case PropType::Entity: return *reinterpret_cast<const EntityRef*>(mem);
    }
    return {};
}

void ScriptHost::write(Script& instance, const PropDesc& prop, const PropValue& value) {
    char* mem = reinterpret_cast<char*>(&instance) + prop.offset;
    // Type must still match: members whose type changed since the value was
    // saved keep their in-class default instead.
    auto assign = [&]<class T>(T*) {
        if (auto* v = std::get_if<T>(&value)) *reinterpret_cast<T*>(mem) = *v;
    };
    switch (prop.type) {
        case PropType::Float:
            // hand-edited scene JSON often writes floats as integers
            if (auto* i = std::get_if<int>(&value)) *reinterpret_cast<float*>(mem) = static_cast<float>(*i);
            else assign(static_cast<float*>(nullptr));
            break;
        case PropType::Int:    assign(static_cast<int*>(nullptr)); break;
        case PropType::Bool:   assign(static_cast<bool*>(nullptr)); break;
        case PropType::Vec3:   assign(static_cast<glm::vec3*>(nullptr)); break;
        case PropType::String: assign(static_cast<std::string*>(nullptr)); break;
        case PropType::Entity: assign(static_cast<EntityRef*>(nullptr)); break;
    }
}

void ScriptHost::captureProps(ScriptSlot& slot) {
    if (!slot.instance) return; // props already authoritative
    const std::span props(slot.desc->props, slot.desc->propCount);
    // A newer editor or a temporarily missing property may still own values
    // we cannot edit. Refresh only those defined by the current class.
    std::erase_if(slot.props, [&](const auto& entry) {
        return std::any_of(props.begin(), props.end(), [&](const PropDesc& p) { return entry.first == p.name; });
    });
    for (const PropDesc& p : props) slot.props.emplace_back(p.name, read(*slot.instance, p));
}

void ScriptHost::applyProps(ScriptSlot& slot) {
    if (!slot.instance) return;
    for (const auto& [name, value] : slot.props)
        for (size_t i = 0; i < slot.desc->propCount; ++i)
            if (name == slot.desc->props[i].name) write(*slot.instance, slot.desc->props[i], value);
}

bool ScriptHost::completeProps(ScriptSlot& slot) const {
    const ScriptClassDesc* desc = findClass(slot.type);
    if (!desc || slot.instance) return true;
    ScriptSlot probe;
    probe.props = slot.props;
    if (!construct(probe, desc, nullptr)) return false;
    applyProps(probe);
    captureProps(probe);
    slot.props = std::move(probe.props);
    return true;
}

std::vector<const ScriptClassDesc*> ScriptHost::classes() const {
    std::vector<const ScriptClassDesc*> out;
    if (library_.registry)
        for (size_t i = 0; i < library_.registry->count; ++i) out.push_back(library_.registry->classes[i]);
    return out;
}

const ScriptClassDesc* ScriptHost::findClass(const std::string& name) const {
    if (library_.registry)
        for (size_t i = 0; i < library_.registry->count; ++i)
            if (name == library_.registry->classes[i]->name) return library_.registry->classes[i];
    return nullptr;
}

} // namespace vke
