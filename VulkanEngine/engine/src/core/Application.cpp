#include "vke/Application.hpp"
#include "vke/GameUI.hpp"
#include "vke/Trace.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>

namespace vke {

Application::Application(const AppConfig& config) : config_(config) {
    window_ = std::make_unique<Window>(config_.width, config_.height, config_.title,
                                       config_.fullscreen);
    renderer_ = std::make_unique<Renderer3D>(*window_);
    audio_ = std::make_unique<Audio>([this](const std::string& path) { return renderer_->resolvePath(path); });
    scene_ = std::make_unique<Scene>();
    network_ = std::make_unique<Network>();
    if (config_.editor || config_.gui)
        editor_ = std::make_unique<EditorGUI>(*window_, *renderer_);
    editorVisible_ = config_.editor;
}

Application::~Application() {
    if (renderer_) renderer_->waitIdle();
}

bool Application::loadScene(const std::string& path) {
    namespace fs = std::filesystem;
    const fs::path file = fs::path(path).lexically_normal();
    const auto& root = renderer_->assetRoot();
    std::error_code ec;
    const auto relative = fs::relative(fs::path(root) / file, root, ec);
    if (root.empty() || !file.is_relative() || file.extension() != ".scene" || ec || relative.empty() ||
        *relative.begin() == ".." || !fs::is_regular_file(fs::path(root) / file, ec)) {
        warn("Cannot load " + path + ". Use a .scene file relative to the project.");
        return false;
    }
    if (!pendingScene_.empty() && pendingScene_ != file) {
        warn("Cannot load " + path + " while " + pendingScene_ + " is queued.");
        return false;
    }
    pendingScene_ = file.generic_string();
    return true;
}

void Application::setRenderMode(RenderMode mode) {
    config_.mode = mode;
    if (mode == RenderMode::OnDemand)
        window_->requestRedraw(); // ensure one more frame so the UI reflects the change
}

void Application::run() {
    start();
    while (step()) {}
    finish();
}

void Application::start() {
    running_ = true;
    onStart();
    lastTime_ = std::chrono::steady_clock::now();
}

void Application::finish() {
    renderer_->waitIdle();
}

bool Application::step(float dt, bool render) {
    if (!running_ || window_->shouldClose()) return false;
    // Continuous: classic game loop. OnDemand: block until input/window
    // events arrive (CAD-style apps burn zero CPU/GPU while idle).
    if (config_.mode == RenderMode::OnDemand && dt <= 0)
        Window::waitEvents(idlePollSeconds());
    else
        Window::pollEvents();

    const auto now = std::chrono::steady_clock::now();
    if (dt <= 0) dt = std::chrono::duration<float>(now - lastTime_).count();
    lastTime_ = now;
    dt = std::min(dt, 0.1f); // clamp after long idle waits / debugger pauses

    // Receive network state before game logic so onUpdate sees fresh
    // replicas; transforms changed by onUpdate go out on the next pump.
    network_->update(*scene_, *renderer_, dt);

    // Advance skinned animation clocks before onUpdate so game code can
    // still override clip/time for this frame (rendered as set).
    if (!paused_) {
        advanceAnimations(dt);
        renderer_->time += dt;
    }

    input_.poll(*window_);
    texts_.clear();
    onUpdate(dt);
    // The fly camera and editor panels are editor-only (and can be hidden
    // at runtime via setEditorVisible); with just config.gui the ImGui
    // layer exists purely for the app's onGui().
    bool editorActive = config_.editor && editorVisible_;
    if (editor_ && editorActive) editor_->processInput(*this, dt);

    if (render) drawFrame();
    return true;
}

void Application::drawFrame() {
    const bool editorActive = config_.editor && editorVisible_;
    if (VkCommandBuffer cmd = renderer_->beginFrame()) {
        if (editor_) {
            editor_->beginFrame();
            if (editorActive) editor_->buildUI(*this);
            onGui();
            const auto view = renderer_->sceneViewport();
            const auto ratio = ImGui::GetIO().DisplayFramebufferScale;
            if (ratio.x > 0 && ratio.y > 0)
                drawGameUI(*scene_, {view.offset.x / ratio.x, view.offset.y / ratio.y},
                           {view.extent.width / ratio.x, view.extent.height / ratio.y});
            drawTexts();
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

void Application::advanceAnimations(float dt) {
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
}

void Application::setPaused(bool paused) {
    paused_ = paused;
    audio_->setPaused(paused);
}

void Application::drawTexts() {
    auto* dl = ImGui::GetBackgroundDrawList();
    // Fonts are bitmaps: the largest one stays sharp at the most sizes.
    ImFont* font = ImGui::GetFont();
    for (ImFont* other : ImGui::GetIO().Fonts->Fonts)
        if (other->FontSize > font->FontSize) font = other;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    for (const Text& t : texts_) {
        const ImVec2 size = font->CalcTextSizeA(t.size, FLT_MAX, 0, t.text.c_str());
        const ImVec2 p{t.at.x * (display.x - size.x), t.at.y * (display.y - size.y)};
        const float shadow = std::max(1.f, t.size / 16);
        dl->AddText(font, t.size, {p.x + shadow, p.y + shadow}, IM_COL32(0, 0, 0, int(160 * t.color.a)), t.text.c_str());
        dl->AddText(font, t.size, p, ImGui::GetColorU32({t.color.r, t.color.g, t.color.b, t.color.a}), t.text.c_str());
    }
}

} // namespace vke
