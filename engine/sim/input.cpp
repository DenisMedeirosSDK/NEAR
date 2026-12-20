#include "sim/input.h"

#include "core/hash.h"

#include <algorithm>
#include <cmath>

namespace nr {

PlayerCommand quantize(const PlayerInput& input) {
    auto axis = [](float value) {
        return static_cast<int8_t>(std::lround(std::clamp(value, -1.f, 1.f) * 127.f));
    };
    PlayerCommand command;
    command.move_x = axis(input.move.x);
    command.move_y = axis(input.move.y);
    long yaw = std::lround(std::remainder(input.yaw, 2.f * kPi) / kPi * 32768.f);
    if (yaw >= 32768) {
        yaw -= 65536; // +pi and -pi are the same direction
    }
    command.yaw = static_cast<int16_t>(yaw);
    command.pitch = static_cast<int16_t>(
        std::lround(std::clamp(input.pitch, -kPi / 2.f, kPi / 2.f) / (kPi / 2.f) * 32767.f));
    command.buttons = input.buttons;
    return command;
}

Vec2 move_of(const PlayerCommand& command) {
    return {static_cast<float>(command.move_x) / 127.f, static_cast<float>(command.move_y) / 127.f};
}

float yaw_of(const PlayerCommand& command) {
    return static_cast<float>(command.yaw) * (kPi / 32768.f);
}

float pitch_of(const PlayerCommand& command) {
    return static_cast<float>(command.pitch) * (kPi / 2.f / 32767.f);
}

PlayerCommand scripted_command(uint8_t slot, uint64_t tick) {
    // A new direction every 1.5 s, different per slot; a slow turn; button 1 for 6 ticks every 2 s.
    const uint64_t leg = tick / 90 + uint64_t{slot} * 7u;
    const uint64_t noise = fnv1a(std::string_view(reinterpret_cast<const char*>(&leg), sizeof(leg)));
    PlayerInput input;
    input.move = {static_cast<float>(static_cast<int>(noise % 3) - 1),
                  static_cast<float>(static_cast<int>((noise >> 8) % 3) - 1)};
    input.yaw = static_cast<float>(tick % 720) * (kPi / 360.f) + static_cast<float>(slot);
    input.buttons = (tick + uint64_t{slot} * 30u) % 120 < 6 ? 1u : 0u;
    return quantize(input);
}

} // namespace nr
