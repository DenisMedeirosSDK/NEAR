#pragma once

// A gamepad made of code. The system sees it as a real one, so what it does goes the whole way through SDL
// and Platform::poll. For tests, without hardware.

#include "core/error.h"
#include "input/devices.h"
#include "platform/platform.h"

#include <cstdint>
#include <string>

struct SDL_Joystick;

namespace nr::platform {

class VirtualGamepad {
public:
    // Connected from here to its destruction; the Platform must outlive it.
    static Result<VirtualGamepad> create(Platform& platform, const std::string& name);

    VirtualGamepad(VirtualGamepad&& other) noexcept;
    VirtualGamepad& operator=(VirtualGamepad&&) = delete;
    VirtualGamepad(const VirtualGamepad&) = delete;
    VirtualGamepad& operator=(const VirtualGamepad&) = delete;
    ~VirtualGamepad();

    // Seen by the next poll().
    void set(input::Pad control, bool down);
    void set_stick(input::Stick stick, const Vec2& position); // -1..1, y up

private:
    VirtualGamepad() = default;

    SDL_Joystick* joystick_ = nullptr;
    uint32_t id_ = 0;
};

} // namespace nr::platform
