#pragma once

// Describe a field beside its actual member. The member type and default
// constructor supply the type and initial value. Visitors use the same table
// for reads, writes, validation, the schema command and ordinary UI controls.
#include "vke/Components.hpp"
#include "vke/Network.hpp"

#include <limits>
#include <span>

namespace vke::fields {

enum class Widget { Automatic, Color, Slider, Custom };
inline constexpr float unlimited = std::numeric_limits<float>::max();

struct Options {
    const char* unit = "";
    float min = -unlimited;
    float max = unlimited;
    float step = .05f;
    Widget widget = Widget::Automatic;
    std::span<const char* const> choices{};
    const char* asset = nullptr;
    bool omitDefault = false;
    bool visible = true; // Inspector only. Hidden values still round-trip.
};

struct Field : Options {
    const char* key;
    const char* label;
    const char* description;

    Field(const char* key, const char* label, const char* description, Options options = {})
        : Options(options), key(key), label(label), description(description) {}
};

template <class Visit>
void components(Visit visit) {
    visit.template operator()<Transform>("transform", "Transform", "Pose relative to the parent.");
    visit.template operator()<SpriteComponent>("sprite", "Sprite", "A textured or solid rectangle in a 2D scene.");
    visit.template operator()<UIComponent>("ui", "Game UI", "Anchored text, image, button, bar or panel.");
    visit.template operator()<SpriteAnimationComponent>("animation", "Sprite Animation", "Sprite sheet and named clips.");
    visit.template operator()<TilemapComponent>("tilemap", "Tilemap", "Rows of characters and a matching tile legend.");
    visit.template operator()<CameraFollowComponent>("follow", "Camera Follow", "Track an entity within world limits.");
    visit.template operator()<ParticleEmitterComponent>("particles", "Particles", "Emit small moving particles.");
    visit.template operator()<CameraComponent>("camera", "Camera", "The view the player sees.");
    visit.template operator()<LightComponent>("light", "Light", "Illuminates surfaces in 3D, sprites and tiles in 2D. A 2D scene with a light is dark where none shines.");
    visit.template operator()<MeshRendererComponent>("meshRenderer", "Mesh Renderer", "A primitive or static mesh.");
    visit.template operator()<SkinnedMeshRendererComponent>("skinnedMesh", "Animated Mesh", "A rigged GLB model.");
    visit.template operator()<BoneAttachmentComponent>("attach", "Bone Attachment", "Fastens this entity to a bone of its parent, an animated model.");
    visit.template operator()<PortalComponent>("portal", "Portal", "An opening facing along the local +Z axis.");
    visit.template operator()<ColliderComponent>("collider", "Collider", "Collision or trigger volume.");
    visit.template operator()<RigidBodyComponent>("rigidBody", "Rigid Body", "Moves during fixed physics steps.");
    visit.template operator()<CharacterComponent>("character", "Character", "Lets a rigid body climb steps and slopes and ride platforms.");
    visit.template operator()<NavAgentComponent>("navAgent", "Nav Agent", "Walks through the level to a target.");
    visit.template operator()<LevelHintComponent>("levelHint", "Level Hint", "What scripts do with this entity, for vke level. The game ignores it.");
    visit.template operator()<AudioSourceComponent>("audio", "Audio Source", "Plays a sound that can follow an entity. For a one-shot at a fixed world position use audio().playAt(clip, position).");
    visit.template operator()<NetworkComponent>("network", "Network", "Every player sees this entity. See vke docs multiplayer.");
}

template <class C>
void defaults(C&) {}
inline void defaults(SkinnedMeshRendererComponent& c) { c.material.shader = "skinned"; }

inline void each(Transform& c, auto visit) {
    visit(Field{"position", "Position", "Translation on X, Y, Z.", {"units"}}, c.position);
    visit(Field{"rotation", "Rotation", "Pitch, yaw, roll. Rotation order Y, X, Z.",
                {.unit = "degrees", .step = .5f}}, c.rotation);
    visit(Field{"scale", "Scale", "Size multiplier on each axis."}, c.scale);
}

inline void each(SpriteComponent& c, auto visit) {
    visit(Field{"color", "Tint", "RGBA multiplier for the image.", {"", 0, 1, .01f, Widget::Color}}, c.color);
    visit(Field{"layer", "Layer", "Higher layers draw on top."}, c.layer);
    visit(Field{"texture", "Texture", "Image file, empty for a solid rectangle.",
                {.widget = Widget::Custom, .asset = "image"}}, c.texturePath);
    visit(Field{"lit", "Lit", "2D lights change its brightness. Turn off for things that glow.",
                {.omitDefault = true}}, c.lit);
    visit(Field{"castShadows", "Shadows", "Blocks 2D lights with its collider, or else its rectangle.",
                {.omitDefault = true}}, c.castShadows);
}

inline void each(CameraComponent& c, auto visit) {
    visit(Field{"fov", "FOV", "Vertical field of view in 3D.", {"degrees", 1, 179, 1, Widget::Slider}}, c.fov);
    visit(Field{"near", "Near", "Distance to the near plane.", {"units", .001f, unlimited, .01f}}, c.nearClip);
    visit(Field{"far", "Far", "Distance to the far plane, beyond the near plane.", {"units", .001f, unlimited, 1}}, c.farClip);
    visit(Field{"orthoSize", "Half height", "Half the height of the view in 2D.", {"units", .001f}}, c.orthoSize);
    visit(Field{"reversedDepth", "Reversed depth", "Improve distant 3D depth precision. Near maps to one, far to zero.",
                {.omitDefault = true}}, c.reversedDepth);
    visit(Field{"primary", "Primary", "Use this camera to render the game.", {.widget = Widget::Custom}}, c.primary);
}

inline void each(LightComponent& c, auto visit) {
    using Type = LightComponent::Type;
    static constexpr const char* types[] = {"directional", "point", "spot"};
    visit(Field{"type", "Type", "Light shape and falloff. In 2D a directional light shines evenly on everything and a spot light points along X.",
                {.choices = types}}, c.type);
    visit(Field{"color", "Color", "RGB of the emitted light.", {"", 0, 1, .01f, Widget::Color}}, c.color);
    visit(Field{"intensity", "Intensity", "Light brightness.", {"", 0}}, c.intensity);
    visit(Field{"range", "Range", "Falloff radius.",
                {.unit = "units", .min = .001f, .step = .1f, .visible = c.type != Type::Directional}}, c.range);
    visit(Field{"innerAngle", "Inner Angle", "Half-angle at full brightness.",
                {.unit = "degrees", .min = 0, .max = 89.9f, .step = .5f, .visible = c.type == Type::Spot}}, c.innerAngle);
    visit(Field{"outerAngle", "Outer Angle", "Half-angle where light ends.",
                {.unit = "degrees", .min = 0, .max = 89.9f, .step = .5f, .visible = c.type == Type::Spot}}, c.outerAngle);
    visit(Field{"layerMask", "Layer mask", "3D mesh layers to light, one bit per layer.",
                {.min = 0, .max = 65535, .step = 1, .omitDefault = true}}, c.layerMask);
    visit(Field{"shadows", "Shadows", "Cast shadows. In 3D for the first directional light and up to four spot lights, in 2D for any point or spot light.",
                {.omitDefault = true, .visible = c.type != Type::Point}}, c.shadows);
}

inline void each(Material& c, auto visit) {
    visit(Field{"albedo", "Albedo", "Base color multiplier in RGBA.", {"", 0, 1, .01f, Widget::Color}}, c.albedo);
    visit(Field{"texture", "Texture", "Base color image.",
                {.widget = Widget::Custom, .asset = "image", .omitDefault = true}}, c.texturePath);
    visit(Field{"uvScale", "Tiling", "Texture coordinate multiplier.",
                {.min = .001f, .omitDefault = true, .visible = !c.texturePath.empty()}}, c.uvScale);
    visit(Field{"cullBackFaces", "Cull back faces", "Draw only front faces of a consistently wound mesh.",
                {.omitDefault = true}}, c.cullBackFaces);
    visit(Field{"transparent", "Transparent", "Show what is behind, by the alpha of albedo and texture.",
                {.omitDefault = true}}, c.transparent);
    visit(Field{"shininess", "Shininess", "Blinn-Phong exponent or shader parameter.", {"", 0, unlimited, 1}}, c.shininess);
    visit(Field{"specular", "Specular", "Highlight strength or shader parameter.", {"", 0, unlimited, .01f}}, c.specular);
    visit(Field{"shader", "Shader", "Built-in or registered shader name.", {.widget = Widget::Custom}}, c.shader);
}

inline void each(MeshLevel& c, auto visit) {
    visit(Field{"distance", "Distance", "Switch at this distance from the camera.", {.unit = "units", .min = .001f}}, c.distance);
    visit(Field{"mesh", "Mesh", "Primitive or model for more distant views.", {.asset = "mesh"}}, c.meshSource);
}

inline void each(MeshRendererComponent& c, auto visit) {
    visit(Field{"lods", "Levels of detail", "Alternative meshes in increasing order of camera distance.",
                {.widget = Widget::Custom, .omitDefault = true}}, c.lods);
    visit(Field{"occluder", "Occluder", "Use an opaque primitive cube to hide objects behind it.",
                {.omitDefault = true}}, c.occluder);
    visit(Field{"lightLayer", "Light layer", "Layer used by 3D light masks.",
                {.min = 0, .max = 15, .step = 1, .omitDefault = true}}, c.lightLayer);
    static constexpr const char* views[] = {"everywhere", "mainView", "portalViews"};
    visit(Field{"mesh", "Mesh", "primitive:cube, primitive:sphere, primitive:plane or model:<file>.",
                {.widget = Widget::Custom, .asset = "mesh"}}, c.meshSource);
    visit(Field{"material", "Material", "Surface appearance.", {.widget = Widget::Custom}}, c.material);
    visit(Field{"visibility", "Visible", "Views in which the mesh is drawn.",
                {.choices = views, .omitDefault = true}}, c.visibility);
    visit(Field{"castShadows", "Shadows", "Turn off for skies and things that surround a light.",
                {.omitDefault = true}}, c.castShadows);
}

inline void each(SkinnedMeshRendererComponent& c, auto visit) {
    visit(Field{"lightLayer", "Light layer", "Layer used by 3D light masks.",
                {.min = 0, .max = 15, .step = 1, .omitDefault = true}}, c.lightLayer);
    visit(Field{"model", "Model", "Rigged GLB file.", {.widget = Widget::Custom, .asset = "skinned"}}, c.modelPath);
    visit(Field{"clip", "Clip", "Animation name, empty for bind pose.", {.widget = Widget::Custom}}, c.clipName);
    visit(Field{"speed", "Speed", "Playback speed multiplier.", {"", -unlimited, unlimited, .01f}}, c.speed);
    visit(Field{"playing", "Playing", "Advance the animation with time."}, c.playing);
    visit(Field{"loop", "Loop", "Restart at the end of the clip."}, c.loop);
    visit(Field{"states", "States", "Animations by the name of what the character does, such as idle, run and jump. "
                "Scripts switch with setState(name).", {.widget = Widget::Custom, .omitDefault = true}}, c.states);
    visit(Field{"state", "State", "State to start in. Replaces clip, speed counts on top.",
                {.widget = Widget::Custom, .omitDefault = true}}, c.state);
    visit(Field{"bones", "Bone offsets", "Local rotations by bone name, applied after blending clips.",
                {.widget = Widget::Custom, .omitDefault = true}}, c.bones);
    visit(Field{"material", "Material", "Surface appearance.", {.widget = Widget::Custom}}, c.material);
}

inline void each(BoneOffset& c, auto visit) {
    visit(Field{"rotation", "Rotation", "Pitch, yaw and roll relative to the animated pose.", {"degrees", -unlimited, unlimited, .5f}}, c.rotation);
}

inline void each(BoneAttachmentComponent& c, auto visit) {
    visit(Field{"bone", "Bone", "Bone of the parent's model, named as in the model. The transform is relative to it.",
                {.widget = Widget::Custom}}, c.bone);
}

inline void each(LevelHintComponent& c, auto visit) {
    visit(Field{"opens", "Opens", "A script takes it out of the way, such as a gate. Its colliders do not block the player."}, c.opens);
    visit(Field{"travel", "Travel", "How far a script moves it from its place and back, such as a lift.", {"units"}}, c.travel);
}

inline void each(AnimationState& c, auto visit) {
    visit(Field{"clip", "Clip", "Animation name in the model."}, c.clip);
    visit(Field{"speed", "Speed", "Playback speed multiplier.", {"", -unlimited, unlimited, .01f}}, c.speed);
    visit(Field{"fade", "Fade", "Time to blend into this state.", {"s", 0, unlimited, .01f}}, c.fade);
    visit(Field{"loop", "Loop", "Restart at the end of the clip."}, c.loop);
    visit(Field{"next", "Next", "State that follows when a clip without loop has ended."}, c.next);
}

inline void each(PortalComponent& c, auto visit) {
    visit(Field{"target", "Leads to", "Portal at the other end.", {.widget = Widget::Custom}}, c.target);
    visit(Field{"size", "Size", "Width and height of the opening.", {"units", .001f, unlimited, .02f}}, c.size);
    visit(Field{"color", "Rim", "RGB rim color.", {"", 0, 1, .01f, Widget::Color}}, c.color);
    visit(Field{"open", "Open", "Opening fraction, zero hides the portal.", {"", 0, 1, .01f, Widget::Slider}}, c.open);
}

inline void each(ColliderComponent& c, auto visit) {
    static constexpr const char* shapes[] = {"box", "sphere", "capsule", "mesh", "cylinder"};
    using Shape = ColliderComponent::Shape;
    visit(Field{"shape", "Shape", "Sphere acts as a circle in 2D. Capsules and flat-ended 3D cylinders stand along Y. Mesh is the surface of a model, 3D only.",
                {.choices = shapes}}, c.shape);
    visit(Field{"size", "Size", "Box dimensions before scaling.",
                {.unit = "units", .min = .001f, .step = .02f, .visible = c.shape == Shape::Box}}, c.size);
    visit(Field{"radius", "Radius", "Sphere, cylinder or capsule radius before scaling.",
                {.unit = "units", .min = .001f, .step = .01f, .visible = c.shape == Shape::Sphere || c.shape == Shape::Capsule || c.shape == Shape::Cylinder}}, c.radius);
    visit(Field{"height", "Height", "Full cylinder or capsule height including ends, before scaling.",
                {.unit = "units", .min = .001f, .step = .02f, .omitDefault = true, .visible = c.shape == Shape::Capsule || c.shape == Shape::Cylinder}}, c.height);
    visit(Field{"mesh", "Mesh", "model:<file> of the surface, empty for the model the entity draws.",
                {.asset = "mesh", .omitDefault = true, .visible = c.shape == Shape::Mesh}}, c.mesh);
    visit(Field{"offset", "Offset", "Local offset from the entity origin.",
                {"units", -unlimited, unlimited, .02f}}, c.offset);
    visit(Field{"trigger", "Trigger", "Report contact instead of blocking."}, c.trigger);
    visit(Field{"layer", "Layer", "Collision layer index. Rays select this layer by its bit.",
                {.min = 0, .max = ColliderComponent::layerCount - 1, .step = 1, .omitDefault = true}}, c.layer);
    visit(Field{"mask", "Mask", "Bit N includes layer N. Both colliders must include each other's layer.",
                {.min = 0, .max = ColliderComponent::allLayers, .step = 1, .omitDefault = true}}, c.mask);
    visit(Field{"friction", "Friction", "Resistance to sliding.", {.min = 0, .step = .01f, .visible = !c.trigger}}, c.friction);
    visit(Field{"bounciness", "Bounciness", "Fraction of speed retained on a bounce.",
                {.min = 0, .max = 1, .step = .01f, .visible = !c.trigger}}, c.bounciness);
}

inline void each(RigidBodyComponent& c, auto visit) {
    visit(Field{"kinematic", "Kinematic", "Moves only by velocity or script and pushes others."}, c.kinematic);
    visit(Field{"mass", "Mass", "Resistance to changes in velocity.",
                {.unit = "kg", .min = .001f, .visible = !c.kinematic}}, c.mass);
    visit(Field{"gravityScale", "Gravity", "Multiplier for project gravity.",
                {.step = .02f, .visible = !c.kinematic}}, c.gravityScale);
    visit(Field{"damping", "Damping", "Rate at which motion fades.",
                {.unit = "1/s", .min = 0, .step = .02f, .visible = !c.kinematic}}, c.damping);
    visit(Field{"keepUpright", "Upright", "Portals change course without turning the body.",
                {.omitDefault = true, .visible = !c.kinematic}}, c.keepUpright);
    visit(Field{"velocity", "Velocity", "Initial linear velocity.", {"units/s"}}, c.velocity);
    visit(Field{"tumble", "Tumble", "Allow impacts and friction to turn a dynamic 3D body.",
                {.omitDefault = true, .visible = !c.kinematic}}, c.tumble);
    visit(Field{"angularVelocity", "Angular velocity", "Initial rotation rate about world axes.",
                {.unit = "rad/s", .omitDefault = true, .visible = c.tumble && !c.kinematic}}, c.angularVelocity);
}

inline void each(CharacterComponent& c, auto visit) {
    visit(Field{"stepHeight", "Step Height", "Highest step it climbs, up to half its collider's height.",
                {.unit = "units", .min = 0, .step = .01f}}, c.stepHeight);
    visit(Field{"maxSlope", "Max Slope", "Steepest ground it stands on.", {"degrees", 0, 89, .5f}}, c.maxSlope);
}

inline void each(NavAgentComponent& c, auto visit) {
    visit(Field{"target", "Target", "Entity to follow. Scripts can also call go(place)."}, c.target);
    visit(Field{"speed", "Speed", "Walking speed.", {"units/s", 0}}, c.speed);
    visit(Field{"turnSpeed", "Turn Speed", "How quickly it faces its way, zero never turns it.", {"degrees/s", 0, unlimited, 5}}, c.turnSpeed);
    visit(Field{"stopDistance", "Stop Distance", "Distance from the goal at which it has arrived.", {"units", 0}}, c.stopDistance);
}

inline void each(AudioSourceComponent& c, auto visit) {
    visit(Field{"clip", "Clip", "WAV, MP3 or FLAC audio file.", {.widget = Widget::Custom, .asset = "audio"}}, c.clip);
    visit(Field{"volume", "Volume", "Playback volume.", {"", 0, 1, .01f, Widget::Slider}}, c.volume);
    visit(Field{"pitch", "Pitch", "Playback speed multiplier.", {"", .1f, 4, .01f}}, c.pitch);
    visit(Field{"loop", "Loop", "Keep playing at the end."}, c.loop);
    visit(Field{"playOnStart", "On start", "Play when the game starts."}, c.playOnStart);
    visit(Field{"spatial", "Spatial", "Quieter with distance from the camera."}, c.spatial);
    visit(Field{"range", "Range", "Distance at which the sound fades out.",
                {.unit = "units", .min = .001f, .step = .1f, .visible = c.spatial}}, c.range);
    visit(Field{"persistent", "Persistent", "Goes on while the game is paused, and in the next scene if that has a persistent source with the same clip.",
                {.omitDefault = true}}, c.persistent);
}

inline void each(UIComponent& c, auto visit) {
    static constexpr const char* kinds[] = {"text", "image", "button", "bar", "panel"};
    // The kind is visited first on load and in the Inspector. Keep custom
    // colors, and let an explicit background below override the default.
    const auto previous = c.defaultBackground();
    visit(Field{"kind", "Kind", "Type of widget. Call focus() on a visible, enabled button to select it.", {.choices = kinds}}, c.kind);
    if (previous != c.defaultBackground() && c.background == previous) c.background = c.defaultBackground();
    const bool label = c.kind == "text" || c.kind == "button";
    visit(Field{"text", "Text", "Display text or button label.", {.visible = label}}, c.text);
    visit(Field{"texture", "Texture", "Image file.", {.widget = Widget::Custom, .asset = "image"}}, c.texturePath);
    visit(Field{"follow", "Follow", "Attach to this entity's world position. Hide when the target is missing or out of view.",
                {.omitDefault = true}}, c.follow);
    visit(Field{"anchor", "Anchor", "Point on the widget attached to the same point in the view or to the followed entity.", {"", 0, 1, .01f}}, c.anchor);
    visit(Field{"offset", "Offset", "Displacement from the anchor.", {"px", -unlimited, unlimited, 1}}, c.offset);
    visit(Field{"size", "Size", "Width and height.", {"px", 1, unlimited, 1}}, c.size);
    visit(Field{"color", "Color", "Foreground RGBA.", {.min = 0, .max = 1, .widget = Widget::Color, .visible = c.kind != "panel"}}, c.color);
    visit(Field{"background", "Background", "Fill RGBA. Transparent by default for text, dark for buttons, bars and panels.",
                {.min = 0, .max = 1, .widget = Widget::Color, .visible = c.kind != "image"}}, c.background);
    visit(Field{"fontSize", "Font Size", "Text size.", {.unit = "px", .min = 1, .max = 512, .step = .5f, .visible = label}}, c.fontSize);
    visit(Field{"outline", "Outline", "Text outline RGBA. Zero alpha disables it.",
                {.min = 0, .max = 1, .widget = Widget::Color, .omitDefault = true, .visible = label}}, c.outline);
    visit(Field{"outlineWidth", "Outline Width", "Thickness around each letter.",
                {.unit = "px", .min = 0, .max = 8, .step = .25f, .omitDefault = true, .visible = label && c.outline.a > 0}}, c.outlineWidth);
    visit(Field{"shadow", "Shadow", "Text shadow RGBA. Zero alpha disables it.",
                {.min = 0, .max = 1, .widget = Widget::Color, .omitDefault = true, .visible = label}}, c.shadow);
    visit(Field{"shadowOffset", "Shadow Offset", "Distance right and down from the text.",
                {.unit = "px", .step = 1, .omitDefault = true, .visible = label && c.shadow.a > 0}}, c.shadowOffset);
    visit(Field{"value", "Value", "Bar fill fraction.",
                {.min = 0, .max = 1, .widget = Widget::Slider, .visible = c.kind == "bar"}}, c.value);
    visit(Field{"order", "Order", "Lower ones are drawn and focused first. May be negative."}, c.order);
    visit(Field{"visible", "Visible", "Show the widget."}, c.visible);
    visit(Field{"enabled", "Enabled", "Allow interaction."}, c.enabled);
}

inline void each(SpriteAnimationComponent& c, auto visit) {
    visit(Field{"columns", "Columns", "Columns in the sprite sheet.", {"", 1, 16384}}, c.columns);
    visit(Field{"rows", "Rows", "Rows in the sprite sheet.", {"", 1, 16384}}, c.rows);
    visit(Field{"clip", "Clip", "Name of the active clip.", {.widget = Widget::Custom}}, c.clip);
    visit(Field{"clips", "Clips", "Animations by name.", {.widget = Widget::Custom}}, c.clips);
    visit(Field{"playing", "Playing", "Advance this clip over time."}, c.playing);
}

inline void each(SpriteClip& c, auto visit) {
    visit(Field{"first", "First", "First frame, starting at zero.", {"", 0}}, c.first);
    visit(Field{"count", "Count", "Number of frames.", {"", 1}}, c.count);
    visit(Field{"fps", "FPS", "Playback rate.", {"frames/s", .001f}}, c.fps);
    visit(Field{"loop", "Loop", "Restart when the clip ends."}, c.loop);
}

inline void each(TilemapComponent& c, auto visit) {
    visit(Field{"tileSize", "Tile Size", "Side length of a tile.", {"units", .001f}}, c.tileSize);
    visit(Field{"layer", "Layer", "Higher layers draw on top."}, c.layer);
    visit(Field{"lit", "Lit", "2D lights change its brightness.", {.omitDefault = true}}, c.lit);
    visit(Field{"rows", "Rows", "One string per row, top to bottom.", {.widget = Widget::Custom}}, c.rows);
    visit(Field{"legend", "Legend", "Map each tile symbol to a tile.", {.widget = Widget::Custom}}, c.legend);
}

inline void each(Tile& c, auto visit) {
    visit(Field{"color", "Color", "Tile RGBA, multiplied with its picture.", {"", 0, 1, .01f, Widget::Color}}, c.color);
    visit(Field{"solid", "Solid", "Blocks rigid bodies."}, c.solid);
    visit(Field{"castShadows", "Shadows", "A solid tile also blocks 2D lights. Turn off for water and pits.",
                {.omitDefault = true}}, c.castShadows);
    visit(Field{"texture", "Texture", "Sprite sheet with the tile's picture, empty for a plain color.",
                {.asset = "image", .omitDefault = true}}, c.texturePath);
    visit(Field{"columns", "Columns", "Columns in the sprite sheet.", {.min = 1, .max = 16384, .omitDefault = true}}, c.columns);
    visit(Field{"rows", "Rows", "Rows in the sprite sheet.", {.min = 1, .max = 16384, .omitDefault = true}}, c.rows);
    visit(Field{"frame", "Frame", "Picture in the sheet, from zero at the top left, right and then down.",
                {.min = 0, .omitDefault = true}}, c.frame);
}

inline void each(CameraFollowComponent& c, auto visit) {
    visit(Field{"target", "Target", "Entity to follow."}, c.target);
    visit(Field{"offset", "Offset", "World offset from the target.", {"units"}}, c.offset);
    visit(Field{"min", "Minimum", "Minimum camera XY position.", {"units"}}, c.min);
    visit(Field{"max", "Maximum", "Maximum camera XY position.", {"units"}}, c.max);
    visit(Field{"speed", "Speed", "Response rate, zero snaps to the target.", {"1/s", 0}}, c.speed);
}

inline void each(ParticleEmitterComponent& c, auto visit) {
    visit(Field{"rate", "Rate", "Particles emitted per second.", {"1/s", 0}}, c.rate);
    visit(Field{"lifetime", "Lifetime", "Time before a particle disappears.", {"s", .001f}}, c.lifetime);
    visit(Field{"size", "Size", "Particle size.", {"units", .001f, unlimited, .01f}}, c.size);
    visit(Field{"spread", "Spread", "Random velocity variation.", {"units/s", 0}}, c.spread);
    visit(Field{"velocity", "Velocity", "Initial velocity.", {"units/s"}}, c.velocity);
    visit(Field{"gravity", "Gravity", "Acceleration.", {"units/s²"}}, c.gravity);
    visit(Field{"color", "Color", "Particle RGBA.", {"", 0, 1, .01f, Widget::Color}}, c.color);
    visit(Field{"layer", "Layer", "Higher layers draw on top."}, c.layer);
    visit(Field{"emitting", "Emitting", "Emit new particles."}, c.emitting);
}

inline void each(NetworkComponent& c, auto visit) {
    visit(Field{"lerpRate", "Smoothing", "How fast other players see it catch up, zero jumps.", {"1/s", 0, unlimited, .1f}}, c.lerpRate);
}

} // namespace vke::fields
