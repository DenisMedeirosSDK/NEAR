#include "platform/platform.h"

#include "core/assert.h"
#include "core/log.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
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

using input::Key;
using input::Pad;

template <class Code, class Control>
struct Pair {
    Code code;
    Control control;
};

// Letters and digits are ranges in both SDL and Key; these are the others.
constexpr std::array kKeys{
    Pair{SDL_SCANCODE_0, Key::Digit0},          Pair{SDL_SCANCODE_SPACE, Key::Space},
    Pair{SDL_SCANCODE_RETURN, Key::Enter},      Pair{SDL_SCANCODE_ESCAPE, Key::Escape},
    Pair{SDL_SCANCODE_TAB, Key::Tab},           Pair{SDL_SCANCODE_BACKSPACE, Key::Backspace},
    Pair{SDL_SCANCODE_DELETE, Key::Delete},     Pair{SDL_SCANCODE_HOME, Key::Home},
    Pair{SDL_SCANCODE_END, Key::End},           Pair{SDL_SCANCODE_PAGEUP, Key::PageUp},
    Pair{SDL_SCANCODE_PAGEDOWN, Key::PageDown}, Pair{SDL_SCANCODE_LSHIFT, Key::LeftShift},
    Pair{SDL_SCANCODE_RSHIFT, Key::RightShift}, Pair{SDL_SCANCODE_LCTRL, Key::LeftCtrl},
    Pair{SDL_SCANCODE_RCTRL, Key::RightCtrl},   Pair{SDL_SCANCODE_LALT, Key::LeftAlt},
    Pair{SDL_SCANCODE_RALT, Key::RightAlt},     Pair{SDL_SCANCODE_UP, Key::Up},
    Pair{SDL_SCANCODE_DOWN, Key::Down},         Pair{SDL_SCANCODE_LEFT, Key::Left},
    Pair{SDL_SCANCODE_RIGHT, Key::Right},
};

constexpr std::array kMouseButtons{
    Pair{SDL_BUTTON_LEFT, Key::MouseLeft},
    Pair{SDL_BUTTON_RIGHT, Key::MouseRight},
    Pair{SDL_BUTTON_MIDDLE, Key::MouseMiddle},
};

constexpr std::array kPads{
    Pair{SDL_GAMEPAD_BUTTON_SOUTH, Pad::South},
    Pair{SDL_GAMEPAD_BUTTON_EAST, Pad::East},
    Pair{SDL_GAMEPAD_BUTTON_WEST, Pad::West},
    Pair{SDL_GAMEPAD_BUTTON_NORTH, Pad::North},
    Pair{SDL_GAMEPAD_BUTTON_BACK, Pad::Back},
    Pair{SDL_GAMEPAD_BUTTON_START, Pad::Start},
    Pair{SDL_GAMEPAD_BUTTON_LEFT_STICK, Pad::LeftStick},
    Pair{SDL_GAMEPAD_BUTTON_RIGHT_STICK, Pad::RightStick},
    Pair{SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, Pad::LeftShoulder},
    Pair{SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, Pad::RightShoulder},
    Pair{SDL_GAMEPAD_BUTTON_DPAD_UP, Pad::DpadUp},
    Pair{SDL_GAMEPAD_BUTTON_DPAD_DOWN, Pad::DpadDown},
    Pair{SDL_GAMEPAD_BUTTON_DPAD_LEFT, Pad::DpadLeft},
    Pair{SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Pad::DpadRight},
};

constexpr float kTriggerPressed = 0.6f;

template <class Pairs>
auto find_control(const Pairs& pairs, int code) -> std::optional<decltype(pairs[0].control)> {
    for (const auto& pair : pairs) {
        if (static_cast<int>(pair.code) == code) {
            return pair.control;
        }
    }
    return std::nullopt;
}

// Takes an int because SDL counts key codes that its enum does not name.
std::optional<Key> key_of(int code) {
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) {
        return static_cast<Key>(std::to_underlying(Key::A) + (code - SDL_SCANCODE_A));
    }
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) {
        return static_cast<Key>(std::to_underlying(Key::Digit1) + (code - SDL_SCANCODE_1));
    }
    return find_control(kKeys, code);
}

// The letter printed on the key where there is one, and the place of the key for the others.
std::optional<Key> typed_key(const SDL_KeyboardEvent& event) {
    if (event.key >= SDLK_A && event.key <= SDLK_Z) {
        return static_cast<Key>(std::to_underlying(Key::A) + static_cast<int>(event.key - SDLK_A));
    }
    return key_of(event.scancode);
}

SDL_SystemCursor system_cursor(Cursor cursor) {
    switch (cursor) {
    case Cursor::Arrow:
        break;
    case Cursor::Text:
        return SDL_SYSTEM_CURSOR_TEXT;
    case Cursor::Move:
        return SDL_SYSTEM_CURSOR_MOVE;
    case Cursor::NorthSouth:
        return SDL_SYSTEM_CURSOR_NS_RESIZE;
    case Cursor::EastWest:
        return SDL_SYSTEM_CURSOR_EW_RESIZE;
    case Cursor::NortheastSouthwest:
        return SDL_SYSTEM_CURSOR_NESW_RESIZE;
    case Cursor::NorthwestSoutheast:
        return SDL_SYSTEM_CURSOR_NWSE_RESIZE;
    case Cursor::Hand:
        return SDL_SYSTEM_CURSOR_POINTER;
    case Cursor::NotAllowed:
        return SDL_SYSTEM_CURSOR_NOT_ALLOWED;
    }
    return SDL_SYSTEM_CURSOR_DEFAULT;
}

constexpr size_t kCursorCount = static_cast<size_t>(Cursor::NotAllowed) + 1;

template <class Control>
constexpr size_t bit(Control control) {
    return static_cast<size_t>(control);
}

} // namespace

struct Platform::State {
    input::Devices devices;
    std::vector<SDL_Gamepad*> handles; // of devices.gamepads, in the same order
    bool gamepads = false;
    std::array<SDL_Cursor*, kCursorCount> cursors{}; // made when first shown
    Cursor cursor = Cursor::Arrow;

    void connect(SDL_JoystickID id);
    void disconnect(SDL_JoystickID id);
    input::Gamepad* find(SDL_JoystickID id);
    void read_held(const Mouse& mouse);
};

void Platform::State::connect(SDL_JoystickID id) {
    if (find(id) != nullptr) {
        return;
    }
    SDL_Gamepad* handle = SDL_OpenGamepad(id);
    if (handle == nullptr) {
        log::warn("platform", "cannot read a gamepad: {}", SDL_GetError());
        return;
    }
    const char* name = SDL_GetGamepadName(handle);
    input::Gamepad gamepad;
    gamepad.id = id;
    gamepad.name = name != nullptr ? name : "gamepad";
    log::info("platform", "gamepad connected: {}", gamepad.name);
    devices.gamepads.push_back(std::move(gamepad));
    handles.push_back(handle);
}

void Platform::State::disconnect(SDL_JoystickID id) {
    for (size_t i = 0; i < handles.size(); ++i) {
        if (devices.gamepads[i].id == id) {
            log::info("platform", "gamepad disconnected: {}", devices.gamepads[i].name);
            SDL_CloseGamepad(handles[i]);
            handles.erase(handles.begin() + static_cast<std::ptrdiff_t>(i));
            devices.gamepads.erase(devices.gamepads.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

input::Gamepad* Platform::State::find(SDL_JoystickID id) {
    const auto found = std::ranges::find(devices.gamepads, id, &input::Gamepad::id);
    return found == devices.gamepads.end() ? nullptr : &*found;
}

void Platform::State::read_held(const Mouse& mouse) {
    input::Keyboard& keyboard = devices.keyboard;
    keyboard.held.reset();
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    for (int code = 0; code < count; ++code) {
        if (keys[code]) {
            if (const std::optional<Key> key = key_of(code)) {
                keyboard.held.set(bit(*key));
            }
        }
    }
    keyboard.held.set(bit(Key::MouseLeft), mouse.left);
    keyboard.held.set(bit(Key::MouseRight), mouse.right);
    keyboard.held.set(bit(Key::MouseMiddle), mouse.middle);

    for (size_t i = 0; i < handles.size(); ++i) {
        SDL_Gamepad* handle = handles[i];
        input::Gamepad& gamepad = devices.gamepads[i];
        const auto axis = [&](SDL_GamepadAxis which) {
            return std::max(static_cast<float>(SDL_GetGamepadAxis(handle, which)) / 32767.f, -1.f);
        };
        const std::bitset<input::kPadCount> before = gamepad.held;
        for (const auto& pair : kPads) {
            gamepad.held.set(bit(pair.control), SDL_GetGamepadButton(handle, pair.code));
        }
        for (const auto& [which, control] : {std::pair{SDL_GAMEPAD_AXIS_LEFT_TRIGGER, Pad::LeftTrigger},
                                             std::pair{SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, Pad::RightTrigger}}) {
            const bool down = axis(which) > kTriggerPressed;
            gamepad.held.set(bit(control), down);
            if (down && !before.test(bit(control))) {
                gamepad.pressed.set(bit(control));
            }
        }
        gamepad.left_stick = {axis(SDL_GAMEPAD_AXIS_LEFTX), -axis(SDL_GAMEPAD_AXIS_LEFTY)};
        gamepad.right_stick = {axis(SDL_GAMEPAD_AXIS_RIGHTX), -axis(SDL_GAMEPAD_AXIS_RIGHTY)};
    }
}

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
    platform.state_ = std::make_unique<State>();
    if (desc.gamepads) {
        platform.state_->gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        if (!platform.state_->gamepads) {
            log::warn("platform", "playing without gamepads: {}", SDL_GetError());
        }
    }
    return platform;
}

Platform::Platform() = default;
Platform::Platform(Platform&& other) noexcept = default;

Platform& Platform::operator=(Platform&& other) noexcept {
    Platform old(std::move(other)); // releases what this one owned on the way out
    std::swap(state_, old.state_);
    return *this;
}

Platform::~Platform() {
    if (!state_) {
        return;
    }
    for (SDL_Gamepad* handle : state_->handles) {
        SDL_CloseGamepad(handle);
    }
    for (SDL_Cursor* cursor : state_->cursors) {
        SDL_DestroyCursor(cursor);
    }
    if (state_->gamepads) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    // The last user also frees what SDL keeps outside the subsystems (hints, thread storage).
    if (SDL_WasInit(0) == 0) {
        SDL_Quit();
    }
}

std::string_view Platform::video_driver() const {
    const char* name = SDL_GetCurrentVideoDriver();
    return name ? name : "";
}

Events Platform::poll() {
    NR_ASSERT(state_, "poll() on a Platform that was moved from");
    Events events;
    input::Keyboard& keyboard = state_->devices.keyboard;
    keyboard.pressed.reset();
    keyboard.mouse_motion = Vec2(0.f);
    for (input::Gamepad& gamepad : state_->devices.gamepads) {
        gamepad.pressed.reset();
    }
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
            if (event.key.repeat) {
                break;
            }
            if (const std::optional<Key> key = typed_key(event.key)) {
                events.typing.keys.push_back({.key = *key, .down = true});
            }
            if (event.key.scancode >= SDL_SCANCODE_F1 && event.key.scancode <= SDL_SCANCODE_F12) {
                events.function_keys |= 1u << (event.key.scancode - SDL_SCANCODE_F1);
            } else if (const std::optional<Key> key = key_of(event.key.scancode)) {
                keyboard.pressed.set(bit(*key));
            }
            break;
        case SDL_EVENT_KEY_UP:
            if (const std::optional<Key> key = typed_key(event.key)) {
                events.typing.keys.push_back({.key = *key, .down = false});
            }
            break;
        case SDL_EVENT_TEXT_INPUT:
            events.typing.text += event.text.text;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (const auto key = find_control(kMouseButtons, event.button.button)) {
                keyboard.pressed.set(bit(*key));
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            keyboard.mouse_motion += Vec2(event.motion.xrel, event.motion.yrel);
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            state_->connect(event.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            state_->disconnect(event.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (input::Gamepad* gamepad = state_->find(event.gbutton.which)) {
                if (const auto pad = find_control(kPads, event.gbutton.button)) {
                    gamepad->pressed.set(bit(*pad));
                }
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
    state_->read_held(events.mouse);
    return events;
}

const input::Devices& Platform::devices() const {
    NR_ASSERT(state_, "devices() on a Platform that was moved from");
    return state_->devices;
}

void Platform::set_cursor(Cursor cursor) {
    NR_ASSERT(state_, "set_cursor() on a Platform that was moved from");
    if (cursor == state_->cursor) {
        return;
    }
    state_->cursor = cursor;
    SDL_Cursor*& shape = state_->cursors[static_cast<size_t>(cursor)];
    if (shape == nullptr) {
        shape = SDL_CreateSystemCursor(system_cursor(cursor));
    }
    // Null where the system has no such shape: the pointer stays as it is.
    if (shape != nullptr) {
        SDL_SetCursor(shape);
    }
}

std::string Platform::clipboard() {
    char* text = SDL_GetClipboardText();
    std::string copy = text != nullptr ? text : "";
    SDL_free(text);
    return copy;
}

void Platform::set_clipboard(const std::string& text) {
    if (!SDL_SetClipboardText(text.c_str())) {
        log::warn("platform", "cannot copy: {}", SDL_GetError());
    }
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

void Window::capture_mouse(bool capture) {
    if (SDL_GetWindowRelativeMouseMode(window_) != capture) {
        SDL_SetWindowRelativeMouseMode(window_, capture);
    }
}

void Window::accept_text(bool accept) {
    if (SDL_TextInputActive(window_) == accept) {
        return;
    }
    if (!(accept ? SDL_StartTextInput(window_) : SDL_StopTextInput(window_))) {
        log::warn("platform", "cannot {} text input: {}", accept ? "start" : "stop", SDL_GetError());
    }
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
