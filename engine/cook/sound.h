#pragma once

#include "assets/sound.h"
#include "core/error.h"

#include <cstddef>
#include <span>

namespace nr::cook {

// Reads a .wav of any rate and sample size, and converts it to assets::kSoundRate and 16 bits. One channel
// stays one, which the mixer can place around; with more, the first two are kept.
Result<assets::Sound> read_sound(std::span<const std::byte> file);

} // namespace nr::cook
