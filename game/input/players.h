#pragma once

// Who is playing on this machine. A device takes a slot when one of its action buttons is pressed; from then
// on it becomes that slot's commands. The simulation sees only the commands.

#include "game/input/controls.h"
#include "game/sim/components.h"
#include "input/devices.h"
#include "sim/input.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace game {

inline constexpr uint8_t kMaxLocalPlayers = 4;

struct LocalPlayer {
    uint8_t slot = 0;
    // 0 is the keyboard with the mouse; otherwise the id of a gamepad. Empty after the gamepad is gone: the
    // player stands still until any free device presses a button and takes the place.
    std::optional<uint32_t> device;
    // Of the camera, every frame; the commands carry them quantized.
    float yaw = 0.f;
    float pitch = kStartPitch;
};

// Which devices without a slot take one when a button is pressed.
enum class Joining : uint8_t {
    Nobody,
    Returning, // only in the place of a gamepad that is gone
    Anybody
};

// What the devices do in a frame.
struct Reading {
    bool playing = true;     // their buttons are the game's; otherwise a menu's, and the players stand still
    bool mouse_busy = false; // the pointer belongs to a tool window: it neither turns nor clicks
    Joining joining = Joining::Anybody;
};

class LocalPlayers {
public:
    explicit LocalPlayers(Controls controls)
        : controls_(std::move(controls)) {}

    // Once per frame.
    void update(const nr::input::Devices& devices, float seconds, const Reading& reading = {});

    // As if a button had been pressed. Nothing when it has a slot or there is none left.
    void join(uint32_t device);
    // Everybody leaves, and the next to join is the first.
    void clear();

    // The ones that people here may take, the lowest first, one bit each. The others are for whoever does not
    // play on a device here. Who already has a slot stays.
    void set_open(uint32_t slots) { open_ = slots; }

    // Into these slots, as many as there are people, in the same order: those that a host gave.
    void move_to(uint32_t slots);

    // The ones that they have, one bit each.
    uint32_t slots() const;

    // Null when nobody here has it.
    const LocalPlayer* find(uint8_t slot) const;

    // Once per tick, ordered by slot. A button pressed and released between two ticks still counts, once.
    std::span<const nr::SlotCommand> commands();

    // Another map of keys and buttons, from the next update() on.
    void use(Controls controls) { controls_ = std::move(controls); }

    const Controls& controls() const { return controls_; }

    // Turns the camera of a slot, such as when its player was put somewhere else.
    void look(uint8_t slot, float yaw);

    // Ordered by slot.
    std::span<const LocalPlayer> players() const { return players_; }

    // The mouse turns this player's camera.
    bool uses_mouse() const;

private:
    struct Intent {
        nr::Vec2 move{0.f};
        nr::Vec2 turn{0.f}; // radians: left, up
        uint32_t held = 0;
        uint32_t pressed = 0;
    };

    struct Buttons {
        uint32_t held = 0;
        uint32_t pending = 0; // pressed since the last tick
        uint32_t ignored = 0; // still down from the press that joined
        nr::Vec2 move{0.f};
    };

    Intent read(const nr::input::Keyboard& keyboard, bool mouse_busy) const;
    Intent read(const nr::input::Gamepad& gamepad, float seconds) const;
    std::optional<Intent> read(uint32_t device, const nr::input::Devices& devices, float seconds,
                               bool mouse_busy) const;
    // Null when it has one already, or none is free. `returning`: only that of a gamepad that is gone.
    const LocalPlayer* take_slot(uint32_t device, bool returning);

    Controls controls_;
    uint32_t open_ = (1u << kMaxLocalPlayers) - 1u;
    std::vector<LocalPlayer> players_;                // by slot
    std::array<Buttons, kMaxLocalPlayers> buttons_{}; // by slot
    std::vector<nr::SlotCommand> commands_;
};

} // namespace game
