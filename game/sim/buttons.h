#pragma once

#include <cstdint>

namespace game {

// What the bits of PlayerCommand::buttons mean: actions, never keys. game/input decides which keys do them.
inline constexpr uint32_t kJump = 1u << 0;
inline constexpr uint32_t kPush = 1u << 1;
inline constexpr uint32_t kRun = 1u << 2;
inline constexpr uint32_t kStart = 1u << 3;

} // namespace game
