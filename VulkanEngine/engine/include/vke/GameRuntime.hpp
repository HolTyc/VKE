#pragma once

#include "Input.hpp"

#include <glm/glm.hpp>
#include <string>

namespace vke {

class Application;
class ScriptHost;

// Runs a scene as a game: scripts, physics and sound, in a fixed order. The
// editor's Play mode and the standalone player share it, so a game behaves the
// same in both.
//
// Every frame: as many onFixedUpdate + physics steps of 1/60 s as time allows,
// then onUpdate with bodies drawn between their last two positions. While the
// game is paused, only buttons, realTime() scripts and scene changes go on.
class GameRuntime {
public:
    static constexpr float fixedStep = 1.f / 60;

    GameRuntime(Application& app, ScriptHost& scripts) : app_(app), scripts_(scripts) {}

    // `scene` is the project-relative file the app has just loaded.
    void start(const std::string& scene);
    void update(float dt);
    void stop();
    int steps() const { return steps_; } // fixed steps since start()

private:
    void dispatchContacts();
    void switchScene();
    void startScripts();
    void pollButtons();

    Application& app_;
    ScriptHost& scripts_;
    Input uiInput_;
    // What scripts may change outside the scene, as it was before start().
    struct {
        glm::vec4 clearColor, postParams;
        glm::vec3 ambientLight;
        float postStrength;
        int portalDepth;
        std::function<float(const std::string&)> inputSource;
    } before_{};
    float remaining_ = 0;
    int steps_ = 0;
};

} // namespace vke
