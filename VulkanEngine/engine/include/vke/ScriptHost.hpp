#pragma once

// Compiles a project's scripts/ folder into a shared library, loads it with
// dlopen and manages the script instances living in ScriptComponent slots.
// Engine symbols inside the library resolve from the host executable, which
// must therefore be linked with ENABLE_EXPORTS (vke-editor is).

#include "Script.hpp"

#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace vke {

class Application;
class Scene;

class ScriptHost {
public:
    // app may be null for headless compile/load checks (--compile-test); it
    // must be set before any instantiate/start/update call.
    explicit ScriptHost(Application* app = nullptr) : app_(app) {}
    ~ScriptHost(); // dlcloses; all instances must already be destroyed

    ScriptHost(const ScriptHost&) = delete;
    ScriptHost& operator=(const ScriptHost&) = delete;

    // Project directory containing scripts/; build artifacts go to <dir>/.vke/.
    void setProjectDir(const std::filesystem::path& dir);

    // ---- compiling -----------------------------------------------------------
    struct Build {
        bool ok = false;
        bool empty = false; // the project has no scripts
        std::string log;    // compiler output, also for warnings
        float seconds = 0;
    };
    // Compiles scripts/**.cpp of a project into one library, rebuilding only
    // what changed. Leaves the old library in place when it fails. `release`
    // is for packaged games: no debug information.
    static Build build(const std::filesystem::path& project, const std::filesystem::path& library, bool release, bool tests = false);
    // The same on this thread, for .vke/scripts.so.
    bool compile(std::string& log);

    // In the background. A call during a build starts another one after it.
    void startBuild();
    bool building() const { return build_.valid(); }
    // The result of a finished build, once. Follow up with swap().
    std::optional<Build> finishedBuild();
    // Changes whenever a script or header is added, edited or removed.
    size_t sourceStamp() const;

    // ---- loading ---------------------------------------------------------------
    // Opens the last compiled library.
    bool load(std::string& log);
    // Opens a library directly, without making a copy next to it.
    bool loadLibrary(const std::filesystem::path& library, std::string& log);

    // Replaces the loaded library with the last compiled one. Scripts keep
    // their property values. If the new library cannot be loaded, the old one
    // stays. Call only in edit mode (stop play first).
    bool swap(Scene& scene, std::string& log);
    // compile() and swap().
    bool reload(Scene& scene, std::string& log);

    // Destroys every script instance in the scene, then dlcloses the library.
    void unload(Scene& scene);

    // Creates instances for every slot whose class exists in the registry and
    // applies the slot's saved property values.
    void instantiate(Scene& scene);

    // Creates an instance for one slot on one entity (Add Component path).
    void instantiateSlot(Entity& entity, ScriptSlot& slot);

    // Play-mode hooks. update() also starts instances added during play.
    void start(Scene& scene);
    void fixedUpdate(Scene& scene, float dt);
    // `dt` is game time and `real` that of the player, for realTime() scripts.
    // Only those run while the game is paused.
    void update(Scene& scene, float dt, float real, bool paused);
    // Tells the scripts of an entity, and of the body it belongs to.
    void teleported(Entity& self, Entity& entry, Entity& exit);
    void request(Entity& self, uint8_t player, const std::string& what);
    void contact(Entity& self, Entity& other, ContactEvent::Type type, const glm::vec3& normal, float speed);

    // Live instance members -> slot.props / slot.props -> live members.
    static void captureProps(ScriptSlot& slot);
    static void applyProps(ScriptSlot& slot);
    // One member of a live instance. A value of another type is ignored.
    static PropValue read(const Script& instance, const PropDesc& prop);
    static void write(Script& instance, const PropDesc& prop, const PropValue& value);
    // Adds the class defaults of properties the slot has no value for. False
    // if the constructor of the class fails.
    bool completeProps(ScriptSlot& slot) const;

    bool loaded() const { return library_.handle != nullptr; }
    std::vector<const ScriptClassDesc*> classes() const;
    const ScriptClassDesc* findClass(const std::string& name) const;

private:
    // Creates, and starts, a script that was added while the game runs. False
    // if there is nothing to run.
    bool created(Entity& entity, ScriptComponent& scripts, size_t slot);
    bool ready(Entity& entity, ScriptComponent& scripts, size_t slot);
    // Runs a hook of every script on one entity.
    template <class F>
    void notify(uint64_t entity, const char* hook, F&& run);

    struct Library {
        void* handle = nullptr;
        const ScriptRegistry* registry = nullptr;
        std::filesystem::path copy; // removed again when the library closes
    };
    static bool open(const std::filesystem::path& path, Library& out, std::string& log);
    bool openCopy(Library& out, std::string& log);
    static void close(Library& library);

    Application* app_;
    Scene* scene_ = nullptr;
    std::filesystem::path projectDir_;
    Library library_;
    std::future<Build> build_;
    bool buildAgain_ = false;
};

} // namespace vke
