#pragma once

#include "Audio.hpp"
#include "EditorGUI.hpp"
#include "Input.hpp"
#include "Navigation.hpp"
#include "Network.hpp"
#include "Physics.hpp"
#include "Renderer3D.hpp"
#include "Scene.hpp"
#include "Session.hpp"
#include "Window.hpp"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace vke {

enum class RenderMode {
    Continuous, // classic game loop: render every frame
    OnDemand    // event-driven: render only when input/window events arrive (CAD-style)
};

struct AppConfig {
    uint32_t    width  = 1600;
    uint32_t    height = 900;
    std::string title  = "VKE Application";
    RenderMode  mode   = RenderMode::Continuous;
    bool        editor = true;      // enable the ImGui editor layer (panels + fly cam)
    bool        gui    = false;     // enable ImGui *without* the editor panels, so
                                    // onGui() can draw game UI (menus, HUDs).
                                    // Implied by editor = true.
    bool        fullscreen = false; // borderless fullscreen on the primary monitor
                                    // (width/height ignored)
};

// How time passes in a game, as its scripts want it. See Script::setPaused.
struct GameTime {
    bool paused = false;
    float scale = 1;
    float of(float dt) const { return paused ? 0 : dt * scale; }
};

// Entry point of the engine. Subclass it, override onStart / onUpdate / onGui,
// then call run().
class Application {
public:
    explicit Application(const AppConfig& config = {});
    virtual ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Blocks until the window closes: start(), step() in a loop, finish().
    void run();
    // Ends the program after this frame. In the editor a game only stops Play.
    virtual void close() { running_ = false; }

    // The same loop one frame at a time, for tools and tests. A positive dt
    // replaces the measured frame time. step() returns false once closed.
    void start();
    bool step(float dt = 0, bool render = true);
    // Render the stepped state without running the script hooks or clock again.
    void drawFrame();
    void finish();

    Scene&      scene() { return *scene_; }
    Session&    session() { return session_; }
    bool loadScene(const std::string& path); // handled by GameRuntime at a frame boundary
    Renderer3D& renderer() { return *renderer_; }
    Window&     window() { return *window_; }
    // Peer-to-peer multiplayer (see Network.hpp). Pumped automatically every
    // frame; call network().host() / .join(pin) to start a session.
    Network&    network() { return *network_; }
    Input&      input() { return input_; }     // polled before every onUpdate
    Physics&    physics() { return physics_; } // stepped by GameRuntime
    Navigation& navigation() { return navigation_; }
    Audio&      audio() { return *audio_; }
    // Shows text for one frame, with `at` from 0,0 (top left) to 1,1. Text
    // grows away from the nearest edge. Needs config.gui or config.editor.
    void drawText(const std::string& text, glm::vec2 at, float size, const glm::vec4& color) {
        texts_.push_back({text, at, size, color});
    }
    // The editor layer, or nullptr when neither config.editor nor config.gui is set.
    EditorGUI*  editorGui() { return editor_.get(); }

    RenderMode renderMode() const { return config_.mode; }
    void setRenderMode(RenderMode mode);

    // In OnDemand mode, forces one more frame to be rendered.
    void requestRedraw() { window_->requestRedraw(); }

    // Runtime fullscreen toggle (forwards to Window).
    void setFullscreen(bool fullscreen) { window_->setFullscreen(fullscreen); }
    bool isFullscreen() const { return window_->isFullscreen(); }

    // Shows/hides the editor panels + fly camera at runtime (needs
    // config.editor = true). While hidden the app behaves like a plain game;
    // onGui() keeps running either way.
    void setEditorVisible(bool visible) { editorVisible_ = visible; }
    bool editorVisible() const { return editorVisible_; }

    // Freezes animations and sound. onUpdate still runs, with the real dt.
    // This is the editor's Pause, apart from the one of the game below.
    void setPaused(bool paused);
    bool paused() const { return paused_; }
    // The pause and speed that the game sets for itself. GameRuntime obeys it.
    const GameTime& gameTime() const { return gameTime_; }
    void setGamePaused(bool paused);
    void setTimeScale(float scale) { gameTime_.scale = scale; }
    // Moves skinned animations on by hand, for single steps while paused.
    void advanceAnimations(float dt);

protected:
    // Bound a wait for external project changes in an OnDemand editor.
    virtual float idlePollSeconds() const { return 0; }
    virtual void onStart() {}
    virtual void onUpdate(float /*dt*/) {}
    virtual void onSceneRendered() {} // optional overlays in the scene pass
    virtual void onGui() {} // extra ImGui windows (called when config.editor or config.gui is set)

private:
    friend class GameRuntime;
    void drawTexts();
    struct Text {
        std::string text;
        glm::vec2 at;
        float size;
        glm::vec4 color;
    };

    AppConfig config_;
    std::unique_ptr<Window>     window_;
    std::unique_ptr<Renderer3D> renderer_;
    std::unique_ptr<Audio>      audio_; // outlives the sounds in the scene
    Session session_;
    std::string pendingScene_;
    std::unique_ptr<Scene>      scene_;
    std::unique_ptr<EditorGUI>  editor_;
    std::unique_ptr<Network>    network_;
    Input input_;
    Physics physics_;
    Navigation navigation_;
    std::vector<Text> texts_;
    bool running_ = false, paused_ = false;
    GameTime gameTime_;
    std::chrono::steady_clock::time_point lastTime_;
    bool editorVisible_ = true; // initialized from config.editor
};

} // namespace vke
