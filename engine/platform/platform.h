#pragma once

// Windows, input devices and operating system events, through SDL3. SDL's headers stay in this module
// (docs/ARQUITETURA.md, section 2.2): the rest of the engine sees only these types.
//
//   nr::Result<nr::platform::Platform> platform = nr::platform::Platform::create();
//   nr::Result<nr::platform::Window> window = nr::platform::Window::create(*platform, {.title = "NEAR"});
//   while (!platform->poll().quit) { ... }

#include "core/error.h"
#include "input/devices.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct SDL_Window;

namespace nr::platform {

struct Extent {
    uint32_t width = 0;
    uint32_t height = 0;

    bool operator==(const Extent&) const = default;
};

struct PlatformDesc {
    // Empty: SDL's choice, or the SDL_VIDEO_DRIVER environment variable. "offscreen" needs no display, so
    // tests and CI use it.
    std::string video_driver;
    // Without gamepads the game still runs: when they cannot be read, the log says why.
    bool gamepads = true;
};

struct WindowDesc {
    std::string title = "NEAR";
    // In screen units; pixel_size() can be larger on high-DPI screens.
    Extent size{.width = 1280, .height = 720};
    bool resizable = true;
    bool hidden = false;
    // The window will be presented to with Vulkan (rhi::Swapchain).
    bool vulkan = false;
};

// In pixels of the window it is over, from the top left.
struct Mouse {
    float x = -1.f;
    float y = -1.f;
    bool left = false;
    bool right = false;
    bool middle = false;
    float wheel = 0.f; // steps since the last poll, positive away from the user
};

// What a person types into a tool: letters are the ones printed on the keys, so Ctrl+Z is where the layout
// has its Z. Players use devices(), where keys are places.
struct KeyChange {
    input::Key key{};
    bool down = false;
};

struct Typing {
    std::vector<KeyChange> keys; // in order, without repeats of a held key
    std::string text;            // UTF-8, accents already composed; only while Window::accept_text is on
};

enum class Cursor : uint8_t {
    Arrow,
    Text,
    Move,
    NorthSouth,
    EastWest,
    NortheastSouthwest,
    NorthwestSoutheast,
    Hand,
    NotAllowed
};

// What happened since the last poll, summed over every window (there is only one so far).
struct Events {
    bool quit = false;          // a window was closed, Alt+F4, or Ctrl+C on the console
    bool resized = false;       // a window's pixel size changed: whatever is sized to it must follow
    uint32_t function_keys = 0; // bit 0 is F1, bit 11 is F12: pressed since the last poll
    Mouse mouse;                // for tools; players use devices()
    Typing typing;
};

// Owns SDL's video subsystem. Create one per process, before any window, and destroy it after the last one.
class Platform {
public:
    static Result<Platform> create(const PlatformDesc& desc = {});

    Platform(Platform&& other) noexcept;
    Platform& operator=(Platform&& other) noexcept;
    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;
    ~Platform();

    // The driver SDL picked: "windows", "x11", "wayland", "offscreen"...
    std::string_view video_driver() const;

    // Reads every pending event. Call once per frame, on the thread that created the Platform.
    Events poll();

    // Keyboard, mouse and connected gamepads as the last poll() found them.
    const input::Devices& devices() const;

    // The shape of the pointer over our windows.
    void set_cursor(Cursor cursor);

    // The system's clipboard, as text; empty when it has none.
    static std::string clipboard();
    static void set_clipboard(const std::string& text);

    // Precise sleep, for pacing frames when nothing else waits (vsync, for example).
    static void sleep(double seconds);

    // Returns when an event arrives or after the timeout, without reading the event. For a minimized window.
    static void wait(double timeout_seconds);

    // Vulkan instance extensions this video driver needs to present to its windows. Empty when it cannot.
    std::vector<std::string> vulkan_instance_extensions() const;

private:
    struct State;

    Platform();
    std::unique_ptr<State> state_; // null after a move
};

class Window {
public:
    static Result<Window> create(Platform& platform, const WindowDesc& desc);

    Window(Window&& other) noexcept;
    Window& operator=(Window&& other) noexcept;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    ~Window();

    // Size of the drawable area in pixels: what a swapchain must match.
    Extent pixel_size() const;
    bool minimized() const;

    // In screen units, like WindowDesc::size. Waits until the system applied it, so pixel_size() and the next
    // poll() already reflect it.
    void set_size(Extent size);
    void set_title(std::string_view title);
    // Hides the pointer and keeps it in the window, so that the mouse can turn a camera without end.
    void capture_mouse(bool capture);
    // Whether what is typed also arrives as text (Events::typing). Off at first: in a game, dead keys and
    // input methods would be in the way.
    void accept_text(bool accept);
    // Of the display the window is on, in Hz; 60 when it is unknown.
    double refresh_rate() const;

    void minimize();
    void restore();

    // A VkSurfaceKHR for this window, returned as an integer so that Vulkan's headers stay out of this
    // module. `instance` is the VkInstance. The caller destroys the surface (vkDestroySurfaceKHR).
    Result<uint64_t> create_vulkan_surface(void* instance) const;

private:
    explicit Window(SDL_Window* window)
        : window_(window) {}

    SDL_Window* window_ = nullptr;
};

} // namespace nr::platform
