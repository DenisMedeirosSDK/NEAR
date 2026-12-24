#pragma once

// Players reach the simulation only as commands (docs/ARQUITETURA.md, section 6.1). Keyboard, gamepad,
// replay, bot and network are interchangeable sources, and the command is quantized even in local play, so
// all of them feed the same bits.

#include "core/math.h"
#include "data/reflect.h"

#include <array>
#include <cstdint>

namespace nr {

inline constexpr uint8_t kMaxPlayers = 8;

// Quantized intent of one player for one tick.
struct PlayerCommand {
    int8_t move_x = 0;    // -127..127, right
    int8_t move_y = 0;    // -127..127, forward
    int16_t yaw = 0;      // absolute angle, full turn over the int16 range
    int16_t pitch = 0;    // -90..90 degrees over -32767..32767
    uint32_t buttons = 0; // mask of actions, not of keys
};
NR_REFLECT(PlayerCommand, move_x, move_y, yaw, pitch, buttons)

struct SlotCommand {
    uint8_t slot = 0;
    PlayerCommand command;
};

// Before quantization: what a device or a bot produces.
struct PlayerInput {
    Vec2 move{0.f};
    float yaw = 0.f;   // radians
    float pitch = 0.f; // radians
    uint32_t buttons = 0;
};

PlayerCommand quantize(const PlayerInput& input);
Vec2 move_of(const PlayerCommand& command);
float yaw_of(const PlayerCommand& command);
float pitch_of(const PlayerCommand& command);

// Commands of the tick being simulated and of the one before, per slot, so systems can see a button go down.
struct PlayerCommands {
    std::array<PlayerCommand, kMaxPlayers> current{};
    std::array<PlayerCommand, kMaxPlayers> previous{};
    uint32_t active = 0; // one bit per slot that sent a command for this tick: who is playing

    bool plays(uint8_t slot) const { return ((active >> slot) & 1u) != 0; }

    bool pressed(uint8_t slot, uint32_t button_mask) const {
        return (current[slot].buttons & button_mask) != 0 && (previous[slot].buttons & button_mask) == 0;
    }
};

// Deterministic fake player for headless runs and tests: walks, turns and presses button 1 now and then.
PlayerCommand scripted_command(uint8_t slot, uint64_t tick);

} // namespace nr
