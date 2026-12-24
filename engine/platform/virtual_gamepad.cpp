#include "platform/virtual_gamepad.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace nr::platform {

namespace {

constexpr int kButtons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;

Sint16 axis(float value) {
    return static_cast<Sint16>(std::lround(std::clamp(value, -1.f, 1.f) * 32767.f));
}

int button_of(input::Pad control) {
    using input::Pad;
    switch (control) {
    case Pad::South:
        return SDL_GAMEPAD_BUTTON_SOUTH;
    case Pad::East:
        return SDL_GAMEPAD_BUTTON_EAST;
    case Pad::West:
        return SDL_GAMEPAD_BUTTON_WEST;
    case Pad::North:
        return SDL_GAMEPAD_BUTTON_NORTH;
    case Pad::Back:
        return SDL_GAMEPAD_BUTTON_BACK;
    case Pad::Start:
        return SDL_GAMEPAD_BUTTON_START;
    case Pad::LeftStick:
        return SDL_GAMEPAD_BUTTON_LEFT_STICK;
    case Pad::RightStick:
        return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    case Pad::LeftShoulder:
        return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    case Pad::RightShoulder:
        return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    case Pad::DpadUp:
        return SDL_GAMEPAD_BUTTON_DPAD_UP;
    case Pad::DpadDown:
        return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    case Pad::DpadLeft:
        return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    case Pad::DpadRight:
        return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    case Pad::LeftTrigger:
    case Pad::RightTrigger:
        break;
    }
    return SDL_GAMEPAD_BUTTON_INVALID;
}

} // namespace

Result<VirtualGamepad> VirtualGamepad::create(Platform& platform, const std::string& name) {
    static_cast<void>(platform); // proves SDL is running
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = kButtons;
    desc.button_mask = (1u << kButtons) - 1;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.name = name.c_str();
    VirtualGamepad gamepad;
    gamepad.id_ = SDL_AttachVirtualJoystick(&desc);
    if (gamepad.id_ == 0) {
        return fail("cannot create a virtual gamepad: {}", SDL_GetError());
    }
    gamepad.joystick_ = SDL_OpenJoystick(gamepad.id_);
    if (gamepad.joystick_ == nullptr) {
        return fail("cannot open the virtual gamepad: {}", SDL_GetError());
    }
    // A trigger at rest is at the low end of its axis, not in the middle.
    gamepad.set(input::Pad::LeftTrigger, false);
    gamepad.set(input::Pad::RightTrigger, false);
    return gamepad;
}

VirtualGamepad::VirtualGamepad(VirtualGamepad&& other) noexcept
    : joystick_(std::exchange(other.joystick_, nullptr))
    , id_(std::exchange(other.id_, 0)) {}

VirtualGamepad::~VirtualGamepad() {
    if (joystick_ != nullptr) {
        SDL_CloseJoystick(joystick_);
    }
    if (id_ != 0) {
        SDL_DetachVirtualJoystick(id_);
    }
}

void VirtualGamepad::set(input::Pad control, bool down) {
    if (control == input::Pad::LeftTrigger || control == input::Pad::RightTrigger) {
        SDL_SetJoystickVirtualAxis(joystick_,
                                   control == input::Pad::LeftTrigger ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER
                                                                      : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                                   down ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN);
        return;
    }
    SDL_SetJoystickVirtualButton(joystick_, button_of(control), down);
}

void VirtualGamepad::set_stick(input::Stick stick, const Vec2& position) {
    const bool left = stick == input::Stick::Left;
    SDL_SetJoystickVirtualAxis(joystick_, left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX,
                               axis(position.x));
    SDL_SetJoystickVirtualAxis(joystick_, left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY,
                               axis(-position.y));
}

} // namespace nr::platform
