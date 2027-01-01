#pragma once

// The one header game scripts include. Deliberately Vulkan/GLFW-free: scripts
// compile against engine headers only and resolve engine symbols from the
// running editor when their shared library is dlopen'ed.

#include "Audio.hpp"
#include "Entity.hpp"
#include "Input.hpp"
#include "Navigation.hpp"
#include "Physics.hpp"
#include "Portal.hpp"
#include "Scene.hpp"
#include "Session.hpp"
#include "Trace.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vke {

class Application;
class Window;
class Renderer3D;
class Network;
class ScriptHost;

// Bumped whenever Script / ScriptRegistry layout changes; the editor refuses
// to load a scripts.so built against a different ABI.
inline constexpr uint32_t VKE_SCRIPT_ABI = 18;

// Base class for game scripts. Subclass it, override the lifecycle hooks and
// expose inspector-editable members with VKE_SCRIPT / VKE_PROPERTY:
//
//     class Rotator : public vke::Script {
//     public:
//         float speed = 90.0f;
//         void onUpdate(float dt) override { transform().rotation.y += speed * dt; }
//         VKE_SCRIPT(Rotator, VKE_PROPERTY(speed))
//     };
//
// The hooks run only while the game is playing; instances also exist in edit
// mode so the Inspector can edit live members.
//
// Move things with a RigidBodyComponent in onFixedUpdate, which always runs 60
// times per second. Use onUpdate, once per drawn frame, for everything visual.
struct Collision {
    Entity& other;
    glm::vec3 normal; // points from the other collider to this one
    float speed;      // how fast they met
};

class Script {
public:
    virtual ~Script() = default;

    virtual void onStart() {}
    virtual void onFixedUpdate(float /*dt*/) {}
    virtual void onUpdate(float /*dt*/) {}
    virtual void onDestroy() {}

    // Called for scripts on the entity with the collider and on the body it
    // belongs to. Exit is not reported when the other entity was destroyed.
    virtual void onCollisionEnter(const Collision&) {}
    virtual void onCollisionExit(Entity& /*other*/) {}
    virtual void onTriggerEnter(Entity& /*other*/) {}
    virtual void onTriggerExit(Entity& /*other*/) {}
    // This entity's rigid body went into one portal and came out of another.
    // Position and velocity have changed already. portalPassage() says how.
    virtual void onTeleport(Entity& /*entry*/, Entity& /*exit*/) {}
    // Multiplayer: another player, or this one, asked for something with
    // request(). Runs only on the computer that owns this entity.
    virtual void onRequest(uint8_t /*player*/, const std::string& /*what*/) {}
    // Return true in menus: onUpdate then goes on while the game is paused,
    // and gets real seconds whatever the time scale is.
    virtual bool realTime() const { return false; }

    Entity&    entity() const    { return *entity_; }
    Transform& transform() const { return entity_->transform(); }
    Scene&     scene() const     { return *scene_; }
    Application& app() const     { return *app_; }

    // Out-of-line on purpose (engine/src/script/Script.cpp): keeps Vulkan/GLFW
    // headers out of script translation units.
    Window&     window() const;
    Renderer3D& renderer() const;
    Network&    network() const;            // multiplayer, see vke/Network.hpp
    // Whether this computer decides about the entity. False only on copies of
    // what another player owns: show those, but do not move or change them.
    bool mine() const;
    // Asks the owner of a networked entity, whoever that is, for something.
    // Its scripts get onRequest.
    void request(Entity& target, const std::string& what) const;
    Input&      input() const;              // named actions: input().pressed("jump")
    Physics&    physics() const;
    Navigation& navigation() const;         // ways through the level: navigation().find(...)
    Audio&      audio() const;              // audio().play("assets/hit.wav")
    // The rigid body that moves this entity: its own or the nearest above it.
    RigidBodyComponent* body() const;
    // Adds an instance of a prefab. Null if the file cannot be read.
    Entity* spawn(const std::string& prefab, const glm::vec3& position) const;
    // Queue a scene change after the update. A missing file leaves this scene intact.
    // In a multiplayer session only the host can, and everyone follows.
    bool loadScene(const std::string& path) const;
    Session& session() const; // typed values carried into the next level
    // Stops scripts, physics, animations and sounds from the next frame on.
    // Buttons, realTime() scripts and persistent sounds go on. A new scene
    // starts running, at normal speed.
    void setPaused(bool paused) const;
    bool paused() const;
    // How fast game time passes, .5 is slow motion. From .01 to 10.
    void setTimeScale(float scale) const;
    float timeScale() const;
    // Shows text for one frame. `at` goes from 0,0 (top left) to 1,1.
    void drawText(const std::string& text, glm::vec2 at, float size = 24,
                  const glm::vec4& color = glm::vec4(1)) const;
    bool keyDown(int key) const;            // key codes: vke/Keys.hpp
    bool mouseButtonDown(int button) const;
    glm::vec2 mousePosition() const;        // cursor position in window pixels
    // Same pixels as mousePosition(). Empty outside the camera's view.
    std::optional<glm::vec2> worldToScreen(glm::vec3 position) const;
    glm::vec2 mouseDelta() const { return input().mouseDelta(); }
    // Hide + lock the cursor for mouse look. Play-stop releases it automatically.
    void setCursorCaptured(bool captured) const;
    bool cursorCaptured() const;

    // Called by the engine when an instance is (re)attached to an entity.
    void _bind(Application* app, Scene* scene, Entity* entity) {
        app_ = app; scene_ = scene; entity_ = entity;
    }

private:
    Application* app_    = nullptr;
    Scene*       scene_  = nullptr;
    Entity*      entity_ = nullptr;
};

// ---------------------------------------------------------------- reflection

enum class PropType { Float, Int, Bool, Vec3, String, Entity };

using PropValue = std::variant<float, int, bool, glm::vec3, std::string, EntityRef>;

struct PropDesc {
    const char* name;
    PropType    type;
    size_t      offset; // byte offset of the member inside the script object
    bool sync = false;
};

struct ScriptClassDesc {
    const char* name;
    Script* (*create)();
    void (*destroy)(Script*);
    const PropDesc* props;
    size_t propCount;
    const char* file;
    int line;
};

struct ScriptRegistry {
    uint32_t abi;
    const ScriptClassDesc* const* classes;
    size_t count;
};

// ------------------------------------------------------------- the component

// Frees a script through the factory that created it, so instances built by a
// dlopen'ed library are deleted by that same library.
struct ScriptDeleter {
    void (*destroy)(Script*) = nullptr;
    void operator()(Script* s) const {
        if (!s) return;
        if (destroy) destroy(s);
        else delete s;
    }
};

// One script attached to an entity. `props` is the serialized state and is
// authoritative whenever `instance` is null (library unloaded, class missing);
// while an instance lives, its members are the live state and props are
// refreshed from them via ScriptHost::captureProps.
struct ScriptSlot {
    std::string type;
    std::vector<std::pair<std::string, PropValue>> props;
    std::unique_ptr<Script, ScriptDeleter> instance;
    const ScriptClassDesc* desc = nullptr; // the class of `instance`, if there is one
    bool started = false;
    bool failed = false; // an exception ended it, no hook runs any more

    void destroyInstance();
};

// Entity component holding any number of scripts. A vector (rather than one
// component type per script) because Entity stores components by type_index —
// one component per type per entity.
struct ScriptComponent : Component {
    std::vector<ScriptSlot> slots;

    void onEntityDestroyed() override {
        for (auto& slot : slots) slot.destroyInstance();
    }

private:
    friend class Entity;
    friend class Script;
    friend class ScriptHost;
    ScriptHost* host_ = nullptr;
    Script* find(Entity& entity, const char* type);
};

template <typename T>
T* Entity::script() {
    static_assert(std::is_base_of_v<Script, T>, "Use get<T>() for components");
    auto* scripts = get<ScriptComponent>();
    if (destroyed_ || !scripts) return nullptr;
    return dynamic_cast<T*>(scripts->find(*this, T::vkeDesc_()->name));
}

// ------------------------------------------------------ registration plumbing

namespace detail {

// Hidden visibility so the editor executable and each dlopen'ed scripts.so get
// their own registry storage even with --export-dynamic in play.
__attribute__((visibility("hidden"))) inline std::vector<const ScriptClassDesc*>&
localClasses() {
    static std::vector<const ScriptClassDesc*> v;
    return v;
}

struct AutoRegister {
    explicit AutoRegister(const ScriptClassDesc* d) { localClasses().push_back(d); }
};

template <class C> constexpr PropType propTypeOf(float C::*)       { return PropType::Float; }
template <class C> constexpr PropType propTypeOf(int C::*)         { return PropType::Int; }
template <class C> constexpr PropType propTypeOf(bool C::*)        { return PropType::Bool; }
template <class C> constexpr PropType propTypeOf(glm::vec3 C::*)   { return PropType::Vec3; }
template <class C> constexpr PropType propTypeOf(std::string C::*) { return PropType::String; }
template <class C> constexpr PropType propTypeOf(EntityRef C::*)   { return PropType::Entity; }

} // namespace detail

} // namespace vke

// Declares one inspector-editable member. Only usable inside VKE_SCRIPT's
// argument list. Supported types: float, int, bool, glm::vec3, std::string,
// vke::EntityRef.
#define VKE_PROPERTY(member)                                                     \
    ::vke::PropDesc{#member, ::vke::detail::propTypeOf(&Self_::member),          \
                    offsetof(Self_, member)}

// The same for multiplayer: whenever the value changes on the computer that
// owns the entity, every other player receives it. See NetworkComponent.
#define VKE_SYNC(member)                                                         \
    ::vke::PropDesc{#member, ::vke::detail::propTypeOf(&Self_::member),          \
                    offsetof(Self_, member), true}

// Registers the script class with the engine. Place it last in the class body;
// list properties with VKE_PROPERTY (or none).
#define VKE_SCRIPT(CLASS, ...)                                                   \
public:                                                                          \
    using Self_ = CLASS;                                                         \
    static const ::vke::ScriptClassDesc* vkeDesc_() {                            \
        static const std::vector<::vke::PropDesc> props_{__VA_ARGS__};           \
        static const ::vke::ScriptClassDesc desc_{                               \
            #CLASS,                                                              \
            []() -> ::vke::Script* { return new CLASS(); },                      \
            [](::vke::Script* s) { delete static_cast<CLASS*>(s); },             \
            props_.data(), props_.size(), __FILE__, __LINE__};                                       \
        return &desc_;                                                           \
    }                                                                            \
    inline static ::vke::detail::AutoRegister vkeReg_{CLASS::vkeDesc_()};

// The entry point the editor dlsym()s out of a compiled scripts.so. Only
// emitted when building scripts (the editor passes -DVKE_SCRIPT_BUILD), so the
// editor executable itself never defines it. Weak so multi-TU script builds
// link even though every TU that includes this header emits it.
#ifdef VKE_SCRIPT_BUILD
extern "C" __attribute__((weak, visibility("default"))) const ::vke::ScriptRegistry*
vkeGetScriptRegistry() {
    static ::vke::ScriptRegistry registry{};
    registry.abi     = ::vke::VKE_SCRIPT_ABI;
    registry.classes = ::vke::detail::localClasses().data();
    registry.count   = ::vke::detail::localClasses().size();
    return &registry;
}
#endif
