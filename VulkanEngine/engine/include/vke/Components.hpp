#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <memory>
#include <string>

namespace vke {

class Mesh;
class SkinnedModel;
class Texture;

// Base class for all components attached to an Entity.
struct Component {
    virtual ~Component() = default;
};

// Position / rotation (Euler angles, degrees) / scale. Every entity has one.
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
};

// Perspective in 3D, orthographic in 2D. The renderer uses the first entity whose camera has primary == true.
struct CameraComponent : Component {
    float fov      = 60.0f;  // vertical field of view, degrees
    float nearClip = 0.1f;
    float farClip  = 500.0f;
    bool  primary  = true;
    float orthoSize = 5.0f; // 2D half-height in world units
};

// XY position and scale, Z rotation (degrees). Higher layers draw on top.
struct SpriteComponent : Component {
    glm::vec4 color{1.0f};
    int layer = 0;
    std::shared_ptr<Texture> texture;
    std::string texturePath; // retain the project-relative path even if the image is missing
};

struct LightComponent : Component {
    enum class Type { Directional = 0, Point = 1, Spot = 2 };

    Type      type = Type::Point;
    glm::vec3 color{1.0f};
    float     intensity = 1.0f;
    float     range     = 10.0f; // point/spot lights: falloff radius
    // Spot lights only: cone half-angles in degrees (direction = transform forward).
    float     innerAngle = 12.0f; // full brightness inside this
    float     outerAngle = 25.0f; // fades to zero at this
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
    // = the renderer's 1x1 white. uvScale multiplies the UVs (push params.z)
    // for tiling. Neither is replicated by NetworkComponent or serialized.
    std::shared_ptr<Texture> texture;
    float       uvScale   = 1.0f;
};

struct MeshRendererComponent : Component {
    std::shared_ptr<Mesh> mesh;
    Material material;
};

// Rigged model + animation playback state. `time` advances automatically
// every frame (dt * speed, wrapped when `loop`); set `clip`/`time` freely
// from game code — play() is the usual way to switch. material.shader picks
// among shaders registered with registerSkinnedShader (default "skinned").
// Not replicated by NetworkComponent: attach the visual locally on each peer.
struct SkinnedMeshRendererComponent : Component {
    std::shared_ptr<SkinnedModel> model;
    Material material;
    int   clip    = 0;     // index into model->clips(); -1 = bind pose
    float time    = 0.0f;  // seconds into the clip
    float speed   = 1.0f;
    bool  loop    = true;
    bool  playing = true;

    // Switches to a clip, restarting only when it actually changes.
    void play(int newClip, bool restart = false) {
        if (clip != newClip || restart) {
            clip = newClip;
            time = 0.0f;
        }
    }
};

} // namespace vke
