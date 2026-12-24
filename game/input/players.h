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
#include <string_view>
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

class LocalPlayers {
public:
    // Slots 0..max_players-1; the others are for whoever does not play on a device here.
    explicit LocalPlayers(Controls controls, uint8_t max_players = kMaxLocalPlayers)
        : controls_(std::move(controls))
        , max_players_(max_players) {}

    // Once per frame. `mouse_busy` is when the pointer belongs to a tool window: then it neither turns nor
    // clicks.
    void update(const nr::input::Devices& devices, float seconds, bool mouse_busy = false);

    // Once per tick, ordered by slot. A button pressed and released between two ticks still counts, once.
    std::span<const nr::SlotCommand> commands();

    // Another map of keys and buttons, from the next update() on.
    void use(Controls controls) { controls_ = std::move(controls); }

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
    void try_join(uint32_t device, const Intent& intent, std::string_view name);

    Controls controls_;
    uint8_t max_players_;
    std::vector<LocalPlayer> players_;
    std::array<Buttons, kMaxLocalPlayers> buttons_{}; // by slot
    std::vector<nr::SlotCommand> commands_;
};

} // namespace game
