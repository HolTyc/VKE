#include "vke/Application.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace vke {

Application::Application(const AppConfig& config) : config_(config) {
    window_ = std::make_unique<Window>(config_.width, config_.height, config_.title,
                                       config_.fullscreen);
    renderer_ = std::make_unique<Renderer3D>(*window_);
    scene_ = std::make_unique<Scene>();
    network_ = std::make_unique<Network>();
    if (config_.editor || config_.gui)
        editor_ = std::make_unique<EditorGUI>(*window_, *renderer_);
    editorVisible_ = config_.editor;
}

Application::~Application() {
    if (renderer_) renderer_->waitIdle();
}

void Application::setRenderMode(RenderMode mode) {
    config_.mode = mode;
    if (mode == RenderMode::OnDemand)
        window_->requestRedraw(); // ensure one more frame so the UI reflects the change
}

void Application::run() {
    running_ = true;
    onStart();

    using clock = std::chrono::steady_clock;
    auto lastTime = clock::now();

    while (running_ && !window_->shouldClose()) {
        // Continuous: classic game loop. OnDemand: block until input/window
        // events arrive (CAD-style apps burn zero CPU/GPU while idle).
        if (config_.mode == RenderMode::OnDemand)
            Window::waitEvents();
        else
            Window::pollEvents();

        auto now = clock::now();
        float dt = std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;
        dt = std::min(dt, 0.1f); // clamp after long idle waits / debugger pauses

        // Receive network state before game logic so onUpdate sees fresh
        // replicas; transforms changed by onUpdate go out on the next pump.
        network_->update(*scene_, *renderer_, dt);

        // Advance skinned animation clocks before onUpdate so game code can
        // still override clip/time for this frame (rendered as set).
        scene_->forEach<SkinnedMeshRendererComponent>(
            [dt](Entity&, SkinnedMeshRendererComponent& smr) {
                if (!smr.playing || !smr.model) return;
                smr.time += dt * smr.speed;
                const float dur = smr.model->clipDuration(smr.clip);
                if (dur <= 0.0f) return;
                if (smr.loop) {
                    smr.time = std::fmod(smr.time, dur);
                    if (smr.time < 0.0f) smr.time += dur; // negative playback speed
                } else {
                    smr.time = std::clamp(smr.time, 0.0f, dur);
                }
            });

        onUpdate(dt);
        // The fly camera and editor panels are editor-only (and can be hidden
        // at runtime via setEditorVisible); with just config.gui the ImGui
        // layer exists purely for the app's onGui().
        bool editorActive = config_.editor && editorVisible_;
        if (editor_ && editorActive) editor_->processInput(*this, dt);

        if (VkCommandBuffer cmd = renderer_->beginFrame()) {
            if (editor_) {
                editor_->beginFrame();
                if (editorActive) editor_->buildUI(*this);
                onGui();
            }
            renderer_->renderScene(*scene_);
            onSceneRendered();
            // Composite the offscreen scene before ImGui so UI stays unfiltered
            // (no-op unless a post-process shader is enabled).
            renderer_->applyPostProcess();
            if (editor_) editor_->render(cmd);
            renderer_->endFrame();
        }
    }

    renderer_->waitIdle();
}

} // namespace vke
