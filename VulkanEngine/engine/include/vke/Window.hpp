#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

struct GLFWwindow;

namespace vke {

// Thin RAII wrapper over a GLFW window configured for Vulkan rendering.
// Tracks resize state and an input "dirty" flag used by event-driven rendering.
class Window {
public:
    // fullscreen = borderless fullscreen on the primary monitor at the desktop
    // resolution (width/height are ignored in that case).
    Window(uint32_t width, uint32_t height, const std::string& title, bool fullscreen = false);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool shouldClose() const;
    VkExtent2D framebufferExtent() const;

    // Size in *screen* coordinates — the space cursorPos() and ImGui use.
    // Equal to framebufferExtent() on Linux; smaller on HiDPI/Retina displays,
    // so use this (not the framebuffer) for any cursor/overlay math.
    VkExtent2D windowExtent() const;

    static void pollEvents();
    static void waitEvents(double timeout = 0);

    // Wakes up a blocked waitEvents() — used to force a redraw in event-driven mode.
    void requestRedraw();

    // Runtime switch between borderless fullscreen (primary monitor, desktop
    // resolution) and a regular window (restores the previous windowed size).
    // The swapchain rebuild happens automatically through the resize flag.
    void setFullscreen(bool fullscreen);
    bool isFullscreen() const;

    bool wasResized() const { return resized_; }
    void clearResized() { resized_ = false; }

    void createSurface(VkInstance instance, VkSurfaceKHR* surface);
    // Instance extensions createSurface() needs. Valid once a window exists.
    static std::vector<const char*> instanceExtensions();
    // True when started with VKE_HEADLESS=1: everything renders, nothing is shown.
    static bool headless();

    bool keyDown(int glfwKey) const;
    bool mouseButtonDown(int glfwButton) const;
    void cursorPos(double& x, double& y) const;
    // Playtest coordinates also reach scripts using window() and UI hit tests.
    void setVirtualCursor(double x, double y) {
        virtualCursor_ = true;
        virtualX_ = x;
        virtualY_ = y;
    }
    bool hasVirtualCursor() const { return virtualCursor_; }

    // Hides the cursor and locks it to the window (mouse-look controllers).
    // The editor releases the capture whenever Play stops.
    void setCursorCaptured(bool captured);
    bool cursorCaptured() const;

    GLFWwindow* handle() const { return window_; }

private:
    GLFWwindow* window_ = nullptr;
    bool virtualCursor_ = false;
    double virtualX_ = 0, virtualY_ = 0;
    bool resized_ = false;
    // Last windowed geometry, restored when leaving fullscreen.
    int windowedX_ = 100, windowedY_ = 100, windowedW_ = 1280, windowedH_ = 720;

    static void framebufferResizeCallback(GLFWwindow* window, int width, int height);
};

} // namespace vke
