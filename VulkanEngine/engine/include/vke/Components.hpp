#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace vke {

class CollisionMesh;
class Mesh;
class Scene;
class SkinnedModel;
struct SkeletonPose;
class Texture;
struct PrefabSource;

// Base class for all components attached to an Entity.
struct Component {
    virtual ~Component() = default;
    // Called while the entity is still complete, just before it is destroyed.
    virtual void onEntityDestroyed() {}
};

// Position / rotation (Euler angles, degrees) / scale. Every entity has one.
// Values are relative to the entity's parent, or to the world without one.
struct Transform : Component {
    glm::vec3 position{0.0f};
    glm::vec3 rotation{0.0f}; // pitch (x), yaw (y), roll (z) in degrees
    glm::vec3 scale{1.0f};

    glm::mat4 rotationMatrix() const {
        glm::mat4 r{1.0f};
        r = glm::rotate(r, glm::radians(rotation.y), {0.0f, 1.0f, 0.0f});
        r = glm::rotate(r, glm::radians(rotation.x), {1.0f, 0.0f, 0.0f});
        r = glm::rotate(r, glm::radians(rotation.z), {0.0f, 0.0f, 1.0f});
        return r;
    }

    glm::mat4 matrix() const {
        glm::mat4 m = glm::translate(glm::mat4{1.0f}, position) * rotationMatrix();
        return glm::scale(m, scale);
    }

    glm::vec3 forward() const { return glm::vec3(rotationMatrix() * glm::vec4(0, 0, -1, 0)); }
    glm::vec3 right()   const { return glm::vec3(rotationMatrix() * glm::vec4(1, 0, 0, 0)); }
    glm::vec3 up()      const { return glm::vec3(rotationMatrix() * glm::vec4(0, 1, 0, 0)); }

    // The transform 2D scenes use: XY position and scale, Z rotation.
    Transform flat() const {
        Transform t;
        t.position = {position.x, position.y, 0.0f};
        t.rotation.z = rotation.z;
        t.scale = {scale.x, scale.y, 1.0f};
        return t;
    }

    // Splits a matrix into position, rotation and scale. Many Euler angles and
    // scale signs describe the same pose, so the result stays as close as it
    // can to `near`. Shear (a rotated child of a non-uniformly scaled parent)
    // has no equivalent here and is dropped.
    static Transform fromMatrix(const glm::mat4& m, const Transform& near);
    // Euler angles for a pure rotation, picked closest to `near`.
    static glm::vec3 eulerFrom(const glm::mat3& rotation, const glm::vec3& near);
};

// Perspective in 3D, orthographic in 2D. The renderer uses the first entity whose camera has primary == true.
struct CameraComponent : Component {
    float fov      = 60.0f;  // vertical field of view, degrees
    float nearClip = 0.1f;
    float farClip  = 500.0f;
    bool  primary  = true;
    bool reversedDepth = false;
    float orthoSize = 5.0f; // 2D half-height in world units
};

// XY position and scale, Z rotation (degrees). Higher layers draw on top.
struct SpriteComponent : Component {
    glm::vec4 color{1.0f};
    int layer = 0;
    std::shared_ptr<Texture> texture;
    std::string texturePath; // retain the project-relative path even if the image is missing
    bool lit = true;          // 2D lights change its brightness
    bool castShadows = false; // it blocks them, with its collider or else its rectangle
};

// UVs of the top-left and bottom-right texel centers of one frame of a sprite
// sheet. Frame zero is at the top left.
glm::vec4 sheetUV(int columns, int rows, int frame, uint32_t textureWidth, uint32_t textureHeight);

// A rectangular sprite sheet. Frame zero is at the top left. Clips share the
// texture on the entity's SpriteComponent. Time belongs to playback, not files.
struct SpriteClip {
    int first = 0, count = 1;
    float fps = 8;
    bool loop = true;
};

struct SpriteAnimationComponent : Component {
    int columns = 1, rows = 1;
    std::map<std::string, SpriteClip> clips;
    std::string clip;
    bool playing = true;
    float time = 0;

    bool play(const std::string& name, bool restart = false);
    int frame() const;
    void advance(float dt);
    // UVs of the top-left and bottom-right texel centers of this frame.
    glm::vec4 uv(uint32_t textureWidth, uint32_t textureHeight) const;
};

// Coordinates in the UI start at the top left of the game viewport. At an
// anchor of (1,0) the widget's top right corner follows the view's top right.
struct UIComponent : Component {
    std::string kind = "text"; // text, image, button, bar or panel
    std::string text, texturePath;
    std::shared_ptr<Texture> texture;
    glm::vec2 anchor{.5f}, offset{0}, size{200, 48};
    uint64_t follow = 0; // Attach the widget's anchor to this entity's projected origin.
    glm::vec4 color{1}, background{0};
    glm::vec4 outline{0}, shadow{0};
    float outlineWidth = 1.5f;
    glm::vec2 shadowOffset{2, 2};
    float fontSize = 24, value = 1; // value fills a bar from 0 to 1
    int order = 0; // drawing and focus order, lowest first
    bool visible = true, enabled = true;

    glm::vec4 defaultBackground() const {
        return kind == "text" || kind == "image" ? glm::vec4(0) : glm::vec4(.12f, .18f, .26f, 1);
    }

    // Runtime only. clicked is true for one update, from mouse, key or pad.
    bool clicked = false, focused = false, hovered = false;
    bool focusRequested = false, automaticFocus = false;
    // Applied before the next keyboard/gamepad input, without clicking.
    void focus() { focusRequested = kind == "button" && visible && enabled; }
    glm::vec2 topLeft(glm::vec2 viewport) const {
        return (viewport - size) * anchor + offset;
    }
};

struct Tile {
    glm::vec4 color{1};      // multiplied with the picture
    bool solid = false;
    bool castShadows = true; // a solid tile also blocks 2D lights
    // A frame of a sprite sheet. Without one, a square in a single color.
    std::string texturePath;
    std::shared_ptr<Texture> texture;
    int columns = 1, rows = 1, frame = 0;
};

// The origin is the center of the top left tile. Columns grow to the right,
// rows down. The renderer and physics use these same local coordinates.
struct TilemapComponent : Component {
    float tileSize = 1;
    int layer = -1;
    bool lit = true; // see SpriteComponent
    std::vector<std::string> rows;
    std::map<std::string, Tile> legend;

    const Tile* tile(char symbol) const {
        auto it = legend.find(std::string(1, symbol));
        return it == legend.end() ? nullptr : &it->second;
    }
};

struct CameraFollowComponent : Component {
    uint64_t target = 0;
    glm::vec3 offset{0};
    glm::vec2 min{-100000}, max{100000}; // world limits for the camera's center
    float speed = 8; // exponential response in 1/s, zero snaps to target
};

struct ParticleEmitterComponent : Component {
    float rate = 10, lifetime = 1, size = .1f, spread = 1;
    glm::vec3 velocity{0, 1, 0}, gravity{0, -1, 0};
    glm::vec4 color{1};
    int layer = 1;
    bool emitting = true;

    struct Particle { glm::vec3 position, velocity; float age; };
    std::vector<Particle> particles;
    float remainder = 0;
};

// Lights meshes in 3D. A 2D scene that has any light is dark where none
// shines: a directional one lights everything evenly there, a spot light
// points along the entity's X axis.
struct LightComponent : Component {
    enum class Type { Directional = 0, Point = 1, Spot = 2 };

    Type      type = Type::Point;
    glm::vec3 color{1.0f};
    float     intensity = 1.0f;
    float     range     = 10.0f; // point/spot lights: falloff radius
    // Spot lights only: cone half-angles in degrees (direction = transform forward).
    float     innerAngle = 12.0f; // full brightness inside this
    float     outerAngle = 25.0f; // fades to zero at this
    // In 3D for the first directional light and up to four spot lights, in 2D
    // for any point or spot light.
    bool      shadows    = false;
    int layerMask = 65535; // 3D mesh light layers
};

// Simple material: a tint, Blinn-Phong parameters and the name of a registered shader.
// Advanced users can register custom GLSL shader pairs via Renderer3D::registerShader.
struct Material {
    glm::vec4   albedo{1.0f};
    float       shininess = 32.0f;
    float       specular  = 0.5f;
    std::string shader    = "basic";
    // Albedo texture (Renderer3D::loadTexture), multiplied with albedo and
    // vertex color by shaders that sample set 2 ("basic"/"skinned" do); null
    // = the model's own textures, if it has any. uvScale multiplies the UVs (push params.z)
    // for tiling. Neither is replicated by NetworkComponent. Scenes store
    // texturePath, which stays set when the image is missing.
    std::shared_ptr<Texture> texture;
    std::string texturePath;
    float       uvScale   = 1.0f;
    // Lets what is behind show through, by the alpha of albedo and texture.
    bool        transparent = false;
    bool cullBackFaces = false;
};

// Lets first-person games show a gun only to the player's own eyes, and the
// player's body only through portals. Editor cameras show everything.
enum class Visibility { Everywhere, MainView, PortalViews };

struct MeshLevel {
    float distance = 10;
    std::string meshSource;
    std::shared_ptr<Mesh> mesh;
};

struct MeshRendererComponent : Component {
    std::shared_ptr<Mesh> mesh;
    std::string meshSource; // Mesh::source of a mesh that could not be loaded
    Material material;
    Visibility visibility = Visibility::Everywhere;
    bool castShadows = true;
    int lightLayer = 0;
    std::vector<MeshLevel> lods;
    bool occluder = false;
};

// One entry of a character's state table: what to play, and how to get there.
struct AnimationState {
    std::string clip;
    float speed = 1;
    float fade = .2f;      // seconds to blend into it from the state before
    bool loop = true;
    std::string next;      // state that follows once a clip without loop has ended
};

struct BoneOffset {
    glm::vec3 rotation{0}; // Local degrees, composed after clip blending.
};

// Rigged model + animation playback state. `time` advances automatically
// every frame (dt * speed, wrapped when `loop`); set `clip`/`time` freely
// from game code — play() is the usual way to switch. material.shader picks
// among shaders registered with registerSkinnedShader (default "skinned").
// Not replicated by NetworkComponent: attach the visual locally on each peer.
struct SkinnedMeshRendererComponent : Component {
    int lightLayer = 0;
    std::shared_ptr<SkinnedModel> model;
    std::string modelPath; // saved in scenes, together with the clip's name
    std::string clipName;  // clip to pick once the model is available
    Material material;
    int   clip    = 0;     // index into model->clips(); -1 = bind pose
    float time    = 0.0f;  // seconds into the clip
    float speed   = 1.0f;
    bool  loop    = true;
    bool  playing = true;
    std::map<std::string, AnimationState> states; // such as idle, run and jump
    std::map<std::string, BoneOffset> bones;
    std::string state;     // the one to start with, empty = just play the clip

    // Switches to a clip at once, restarting only when it actually changes.
    void play(int newClip, bool restart = false) {
        if (clip != newClip || restart) fadeTo(newClip, 0);
        current.clear();
    }
    // Blends into a clip by name. False when the model has none like that.
    bool play(const std::string& name, float fade = .2f);
    // Blends into an entry of `states`. Nothing happens if it is already
    // playing, so this can be called every frame. False for unknown names.
    bool setState(const std::string& name);
    // Replace a local offset. Zero restores the animated pose. False for an unknown bone.
    bool setBoneRotation(const std::string& name, glm::vec3 degrees);

    // Runtime only.
    std::string current; // the state being played
    std::string entered; // the value of `state` that was last acted upon
    struct Layer {       // an older clip that is still fading out
        int clip;
        float time, speed;
        bool loop;
        float weight, fade;
    };
    std::vector<Layer> fading; // oldest first, each blended over the one before
    float weight = 1, fade = 0; // the same for the current clip
    void fadeTo(int newClip, float seconds);
    void advance(float dt);
    SkeletonPose pose() const; // everything blended
    glm::mat4 joint(const std::string& name) const; // of that pose, in model space
};

// Fastens an entity to a bone of its parent, which has to be an animated
// model. The entity's transform is then relative to the bone. Only position
// and rotation of the bone count, so things keep their size on any rig.
struct BoneAttachmentComponent : Component {
    std::string bone;
    glm::mat4 pose{1.0f}; // runtime: the bone, relative to the parent
};
void updateAttachments(Scene& scene); // after scripts have posed the models

inline void SkinnedMeshRendererComponent::fadeTo(int newClip, float seconds) {
    const auto it = states.find(current);
    const AnimationState* now = it == states.end() ? nullptr : &it->second;
    if (seconds > 0) {
        if (fading.size() == 4) fading.erase(fading.begin()); // hardly visible any more
        fading.push_back({clip, time, speed * (now ? now->speed : 1), now ? now->loop : loop, weight, fade});
    } else fading.clear();
    clip = newClip;
    time = 0;
    weight = seconds > 0 ? 0.f : 1.f;
    fade = seconds;
}

// What a collider touches with. Without a RigidBodyComponent on the entity or
// above it, the collider is part of the static level. Colliders on children
// belong to their parent's body.
struct ColliderComponent : Component {
    static constexpr int layerCount = 16;
    static constexpr int allLayers = (1 << layerCount) - 1;
    static constexpr int layerBit(int layer) {
        return layer >= 0 && layer < layerCount ? 1 << layer : 0;
    }
    int layer = 0;
    int mask = allLayers;
    bool collidesWith(const ColliderComponent& other) const {
        return (mask & layerBit(other.layer)) && (other.mask & layerBit(layer));
    }

    enum class Shape { Box, Sphere, Capsule, Mesh, Cylinder };
    Shape shape = Shape::Box;   // a sphere is a circle in 2D
    glm::vec3 size{1.0f};       // box edges, before the entity's scale
    float radius = 0.5f;
    float height = 2.0f;        // full length along Y, including capsule ends
    std::string mesh;           // "model:<file>", empty = what the entity draws. 3D only.
    glm::vec3 offset{0.0f};
    bool  trigger    = false;   // reports overlap instead of blocking
    float friction   = 0.4f;
    float bounciness = 0.0f;    // 1 = keeps its speed

    std::shared_ptr<const CollisionMesh> surface; // the mesh, once Physics has read it
    std::string surfaceSource = "?";
};

// Moves an entity with vke::Physics while the game runs. Set `velocity` from
// scripts, preferably in onFixedUpdate.
struct RigidBodyComponent : Component {
    glm::vec3 velocity{0.0f};
    float mass = 1.0f;
    float gravityScale = 1.0f;
    float damping = 0.0f;       // how quickly motion fades
    bool  kinematic = false;    // follows `velocity` and pushes others, but nothing pushes it
    bool  keepUpright = false;  // portals change its course but do not turn the entity
    bool tumble = false;       // dynamic 3D bodies only
    glm::vec3 angularVelocity{0}; // world radians per second
    bool  grounded = false;     // standing on something, updated every step
    uint64_t  ground = 0;       // uuid of the entity it stands on
    glm::vec3 groundNormal{0.0f}, groundVelocity{0.0f};

    // Positions of the last two steps and the one being shown (Physics).
    glm::vec3 previous{0.0f}, current{0.0f}, shown{0.0f};
    bool placed = false;
    glm::vec3 previousRotation{0}, currentRotation{0}, shownRotation{0};
    bool turned = false;
    bool sleeping = false; // runtime only, a supported tumbling body at rest
    float quietTime = 0;
    glm::vec3 restPosition{0};
    glm::mat3 restOrientation{1};
    // Portals (Physics): the one it is halfway through, and the plane it came
    // out of in the last step (zero = none).
    uint64_t through = 0;
    glm::vec4 cameOut{0.0f};
};

// Lets a rigid body with a collider, best a capsule, walk through a level:
// up steps and slopes, along moving platforms, and standing still without
// friction. While `grounded`, its velocity is relative to the ground and stays
// horizontal. Scripts set that and, to jump, a velocity upwards.
struct CharacterComponent : Component {
    float stepHeight = 0.35f;   // up to half the collider's height
    float maxSlope   = 45.0f;   // degrees, steeper ground makes it slide
};

// Walks along the ground to a place or after an entity. Works on a rigid body
// with a collider, best with a CharacterComponent. See vke/Navigation.hpp.
struct NavAgentComponent : Component {
    enum class State { Idle, Moving, Arrived, NoPath };

    float speed = 3.5f;
    float turnSpeed = 540.0f;   // degrees per second towards its way, 0 = never turns
    float stopDistance = 0.5f;  // from the goal, sideways
    uint64_t target = 0;        // uuid of an entity to follow

    void go(const glm::vec3& place) { stop(), destination = place, going = true, state = State::Moving; }
    void follow(uint64_t entity) { stop(), target = entity, state = State::Moving; }
    void stop() { target = 0, going = false, level = 0, state = State::Idle, path.clear(), problem.clear(); }

    // Runtime only.
    State state = State::Idle;
    std::string problem;         // why there is no path
    std::vector<glm::vec3> path; // corners on the ground
    size_t corner = 0;           // the one it walks to
    glm::vec3 destination{0.0f}, planned{0.0f};
    bool going = false, halt = false;
    uint64_t level = 0;          // for which version of the level it looked for a path
    float age = 0;               // and how many seconds ago
};

// What scripts do with an entity, for `vke level`. The game ignores it.
struct LevelHintComponent : Component {
    bool opens = false;      // taken out of the way, such as a gate that rises
    glm::vec3 travel{0.0f};  // how far it is moved from its place, such as a lift
};

// An opening in a wall that leads to another portal, in 3D scenes. It shows
// the view from there, and rigid bodies pass through it. See Portal.hpp for
// how to place one. The wall needs no hole.
struct PortalComponent : Component {
    uint64_t target = 0;           // uuid of the other portal
    glm::vec2 size{1.4f, 2.3f};
    glm::vec3 color{0.1f, 0.5f, 1.0f};
    float open = 1.0f;             // 0 = closed and invisible; animate it to open
};

struct AudioVoice; // a sound being played, see Audio.hpp

struct AudioSourceComponent : Component {
    std::string clip;           // .wav, .mp3 or .flac, relative to the project
    float volume = 1.0f;
    float pitch  = 1.0f;
    float range  = 20.0f;       // distance at which a spatial sound fades out
    bool  loop        = false;
    bool  playOnStart = true;
    bool  spatial     = false;  // heard from the entity's position
    // Music that goes on while the game is paused, and in the next scene if
    // that has a persistent source with the same clip.
    bool  persistent  = false;

    void play() { command = Command::Play; } // from the beginning
    void stop() { command = Command::Stop; }
    bool playing() const;

    enum class Command { Start, None, Play, Stop } command = Command::Start;
    std::shared_ptr<AudioVoice> voice;
};

// Marks an entity that came from a prefab file. Scenes store only what differs
// from the file, so later changes to the prefab reach every instance. See
// SceneSerializer for creating and unpacking instances.
struct PrefabLink : Component {
    std::string path;      // the .prefab file, relative to the project
    uint64_t instance = 0; // uuid of the instance's root entity
    uint64_t source = 0;   // this entity's id inside the prefab file
    std::shared_ptr<const PrefabSource> base; // null while the file is missing
    std::string unresolved; // the scene's own data, kept while it is missing
};

} // namespace vke
