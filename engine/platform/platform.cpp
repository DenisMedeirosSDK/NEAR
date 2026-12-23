#include "platform/platform.h"

#include "core/assert.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace nr::platform {

namespace {

std::string available_drivers() {
    std::string names;
    for (int i = 0; i < SDL_GetNumVideoDrivers(); ++i) {
        names += (i == 0 ? "" : ", ");
        names += SDL_GetVideoDriver(i);
    }
    return names.empty() ? "none" : names;
}

} // namespace

Result<Platform> Platform::create(const PlatformDesc& desc) {
    // SDL keeps the hint for the whole process, so an earlier Platform's choice must not leak into this one.
    if (desc.video_driver.empty()) {
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    } else {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, desc.video_driver.c_str());
    }
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        const std::string driver = desc.video_driver.empty() ? "default" : desc.video_driver;
        return fail(
            "cannot start SDL video with the {} driver: {}; drivers built in: {}. Without a display, use the "
            "offscreen driver",
            driver, SDL_GetError(), available_drivers());
    }
    Platform platform;
    platform.owner_ = true;
    return platform;
}

Platform::Platform(Platform&& other) noexcept
    : owner_(std::exchange(other.owner_, false)) {}

Platform& Platform::operator=(Platform&& other) noexcept {
    Platform old(std::move(other)); // releases what this one owned on the way out
    std::swap(owner_, old.owner_);
    return *this;
}

Platform::~Platform() {
    if (!owner_) {
        return;
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    // The last user also frees what SDL keeps outside the subsystems (hints, thread storage).
    if (SDL_WasInit(0) == 0) {
        SDL_Quit();
    }
    owner_ = false;
}

std::string_view Platform::video_driver() const {
    const char* name = SDL_GetCurrentVideoDriver();
    return name ? name : "";
}

Events Platform::poll() {
    NR_ASSERT(owner_, "poll() on a Platform that was moved from");
    Events events;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            events.quit = true;
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            events.resized = true;
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!event.key.repeat && event.key.scancode >= SDL_SCANCODE_F1 &&
                event.key.scancode <= SDL_SCANCODE_F12) {
                events.function_keys |= 1u << (event.key.scancode - SDL_SCANCODE_F1);
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            events.mouse.wheel += event.wheel.y;
            break;
        default:
            break;
        }
    }
    if (SDL_Window* window = SDL_GetMouseFocus(); window != nullptr) {
        const SDL_MouseButtonFlags buttons = SDL_GetMouseState(&events.mouse.x, &events.mouse.y);
        const float density = SDL_GetWindowPixelDensity(window);
        events.mouse.x *= density;
        events.mouse.y *= density;
        events.mouse.left = (buttons & SDL_BUTTON_LMASK) != 0;
        events.mouse.right = (buttons & SDL_BUTTON_RMASK) != 0;
        events.mouse.middle = (buttons & SDL_BUTTON_MMASK) != 0;
    }
    return events;
}

void Platform::sleep(double seconds) {
    if (seconds > 0.0) {
        SDL_DelayPrecise(static_cast<Uint64>(seconds * 1e9));
    }
}

void Platform::wait(double timeout_seconds) {
    const double milliseconds = std::clamp(timeout_seconds * 1000.0, 0.0, 60'000.0);
    SDL_WaitEventTimeout(nullptr, static_cast<Sint32>(std::ceil(milliseconds)));
}

std::vector<std::string> Platform::vulkan_instance_extensions() const {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    std::vector<std::string> extensions;
    for (Uint32 i = 0; names != nullptr && i < count; ++i) {
        extensions.emplace_back(names[i]);
    }
    return extensions;
}

Result<Window> Window::create(Platform& platform, const WindowDesc& desc) {
    static_cast<void>(platform); // proves SDL video is running
    if (desc.size.width == 0 || desc.size.height == 0 || desc.size.width > 16384 ||
        desc.size.height > 16384) {
        return fail("window size {}x{} is invalid; use 1..16384 on each side", desc.size.width,
                    desc.size.height);
    }
    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (desc.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (desc.hidden) {
        flags |= SDL_WINDOW_HIDDEN;
    }
    if (desc.vulkan) {
        flags |= SDL_WINDOW_VULKAN;
    }
    SDL_Window* window = SDL_CreateWindow(desc.title.c_str(), static_cast<int>(desc.size.width),
                                          static_cast<int>(desc.size.height), flags);
    if (window == nullptr) {
        return fail("cannot create the window: {}", SDL_GetError());
    }
    return Window(window);
}

Window::Window(Window&& other) noexcept
    : window_(std::exchange(other.window_, nullptr)) {}

Window& Window::operator=(Window&& other) noexcept {
    Window old(std::move(other)); // destroys this one's window on the way out
    std::swap(window_, old.window_);
    return *this;
}

Window::~Window() {
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
}

Extent Window::pixel_size() const {
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    return {.width = static_cast<uint32_t>(std::max(width, 0)),
            .height = static_cast<uint32_t>(std::max(height, 0))};
}

bool Window::minimized() const {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
}

void Window::set_size(Extent size) {
    SDL_SetWindowSize(window_, static_cast<int>(size.width), static_cast<int>(size.height));
    SDL_SyncWindow(window_);
}

double Window::refresh_rate() const {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
    return mode != nullptr && mode->refresh_rate > 0.f ? static_cast<double>(mode->refresh_rate) : 60.0;
}

void Window::minimize() {
    SDL_MinimizeWindow(window_);
    SDL_SyncWindow(window_);
}

void Window::restore() {
    SDL_RestoreWindow(window_);
    SDL_SyncWindow(window_);
}

Result<uint64_t> Window::create_vulkan_surface(void* instance) const {
    VkSurfaceKHR surface = nullptr;
    if (!SDL_Vulkan_CreateSurface(window_, static_cast<VkInstance>(instance), nullptr, &surface)) {
        return fail("cannot create a Vulkan surface for the window: {}", SDL_GetError());
    }
    return reinterpret_cast<uint64_t>(surface);
}

void Window::set_title(std::string_view title) {
    const std::string text(title);
    SDL_SetWindowTitle(window_, text.c_str());
}

} // namespace nr::platform
