#include "vke/Window.hpp"

#include <GLFW/glfw3.h>

#include <cstdlib>
#include <stdexcept>

namespace vke {

namespace {
int s_windowCount = 0;
}

Window::Window(uint32_t width, uint32_t height, const std::string& title, bool fullscreen) {
    if (s_windowCount++ == 0) {
#ifdef GLFW_PLATFORM_NULL // GLFW 3.4
        // Render without a display server, for tests and scripted screenshots.
        // Needs a driver with VK_EXT_headless_surface (Mesa has it).
        if (const char* headless = std::getenv("VKE_HEADLESS"); headless && *headless == '1')
            glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
#endif
        if (!glfwInit())
            throw std::runtime_error("Failed to initialize GLFW");
        if (!glfwVulkanSupported())
            throw std::runtime_error("GLFW: Vulkan is not supported on this system");
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

    windowedW_ = static_cast<int>(width);
    windowedH_ = static_cast<int>(height);

    GLFWmonitor* monitor = nullptr;
    if (fullscreen) {
        // Borderless fullscreen: take the desktop video mode so no mode switch
        // happens and alt-tab stays instant.
        monitor = glfwGetPrimaryMonitor();
        if (const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr) {
            glfwWindowHint(GLFW_RED_BITS, mode->redBits);
            glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
            glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
            glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
            width  = static_cast<uint32_t>(mode->width);
            height = static_cast<uint32_t>(mode->height);
        }
    }

    window_ = glfwCreateWindow(static_cast<int>(width), static_cast<int>(height),
                               title.c_str(), monitor, nullptr);
    if (!window_)
        throw std::runtime_error("Failed to create GLFW window");

    glfwSetWindowUserPointer(window_, this);
    glfwSetFramebufferSizeCallback(window_, framebufferResizeCallback);
}

Window::~Window() {
    glfwDestroyWindow(window_);
    if (--s_windowCount == 0)
        glfwTerminate();
}

void Window::framebufferResizeCallback(GLFWwindow* window, int, int) {
    auto* self = static_cast<Window*>(glfwGetWindowUserPointer(window));
    self->resized_ = true;
}

bool Window::shouldClose() const {
    return glfwWindowShouldClose(window_);
}

VkExtent2D Window::framebufferExtent() const {
    int w = 0, h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    return {static_cast<uint32_t>(w), static_cast<uint32_t>(h)};
}

VkExtent2D Window::windowExtent() const {
    int w = 0, h = 0;
    glfwGetWindowSize(window_, &w, &h);
    return {static_cast<uint32_t>(w), static_cast<uint32_t>(h)};
}

void Window::pollEvents() { glfwPollEvents(); }
void Window::waitEvents(double timeout) {
    if (timeout > 0) glfwWaitEventsTimeout(timeout);
    else glfwWaitEvents();
}
void Window::requestRedraw() { glfwPostEmptyEvent(); }

bool Window::isFullscreen() const {
    return glfwGetWindowMonitor(window_) != nullptr;
}

void Window::setFullscreen(bool fullscreen) {
    if (fullscreen == isFullscreen()) return;

    if (fullscreen) {
        glfwGetWindowPos(window_, &windowedX_, &windowedY_);
        glfwGetWindowSize(window_, &windowedW_, &windowedH_);
        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        if (const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr)
            glfwSetWindowMonitor(window_, monitor, 0, 0, mode->width, mode->height,
                                 mode->refreshRate);
    } else {
        glfwSetWindowMonitor(window_, nullptr, windowedX_, windowedY_,
                             windowedW_, windowedH_, 0);
    }
    resized_ = true; // force a swapchain rebuild even if the callback is missed
}

bool Window::headless() {
#ifdef GLFW_PLATFORM_NULL // GLFW 3.4
    return glfwGetPlatform() == GLFW_PLATFORM_NULL;
#else
    return false;
#endif
}

std::vector<const char*> Window::instanceExtensions() {
    // GLFW 3.4 has no surface for its null platform, so createSurface() makes one.
    if (headless()) return {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
    uint32_t count = 0;
    const char** names = glfwGetRequiredInstanceExtensions(&count);
    return {names, names + count};
}

void Window::createSurface(VkInstance instance, VkSurfaceKHR* surface) {
    if (headless()) {
        auto create = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateHeadlessSurfaceEXT"));
        VkHeadlessSurfaceCreateInfoEXT info{};
        info.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
        if (!create || create(instance, &info, nullptr, surface) != VK_SUCCESS)
            throw std::runtime_error("Failed to create headless surface");
        return;
    }
    if (glfwCreateWindowSurface(instance, window_, nullptr, surface) != VK_SUCCESS)
        throw std::runtime_error("Failed to create window surface");
}

bool Window::keyDown(int glfwKey) const {
    return glfwGetKey(window_, glfwKey) == GLFW_PRESS;
}

bool Window::mouseButtonDown(int glfwButton) const {
    return glfwGetMouseButton(window_, glfwButton) == GLFW_PRESS;
}

void Window::cursorPos(double& x, double& y) const {
    if (virtualCursor_) {
        x = virtualX_;
        y = virtualY_;
        return;
    }
    glfwGetCursorPos(window_, &x, &y);
}

void Window::setCursorCaptured(bool captured) {
    glfwSetInputMode(window_, GLFW_CURSOR,
                     captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
}

bool Window::cursorCaptured() const {
    return glfwGetInputMode(window_, GLFW_CURSOR) == GLFW_CURSOR_DISABLED;
}

} // namespace vke
