#pragma once

// A sound as the mixer reads it: cooked from the .wav files in assets/ (engine/cook/sound.h).

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nr::assets {

// Every cooked sound has this rate, and so does the mixer.
inline constexpr uint32_t kSoundRate = 48000;

struct Sound {
    uint32_t channels = 1;        // 1, or 2 with left and right taking turns in `samples`
    std::vector<int16_t> samples; // `channels` for each frame

    size_t frames() const { return samples.size() / channels; }

    bool operator==(const Sound&) const = default;
};

// The bytes of a .wav file with it.
std::vector<std::byte> encode_wav(const Sound& sound);

} // namespace nr::assets
