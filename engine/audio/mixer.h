#pragma once

// Adds up the sounds that are playing. It has no thread, device or clock: the same calls give the same
// samples, which is how tests and tools hear it. audio/sounds.h is what a game uses.

#include "assets/sound.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace nr::audio {

// How many sounds are heard at once (docs/OTIMIZACOES.md, section 7).
inline constexpr size_t kVoices = 64;

struct Play {
    float gain = 1.f;     // 1 is as recorded
    float pan = 0.f;      // -1 left, 0 middle, 1 right
    float pitch = 1.f;    // 2 is twice as fast, one octave above
    uint8_t priority = 0; // the highest stays when there are too many
    bool loop = false;
};

class Mixer {
public:
    // Starts a sound, which has to stay where it is until it ends or forget(). `voice` names it in the other
    // calls. With all voices taken, the least important gives its place: the lowest priority, then the
    // quietest. When that is the new one, nothing starts.
    void play(uint32_t voice, const assets::Sound& sound, const Play& how);

    // Reach the new values, or silence, in a few milliseconds, to not click. A voice that ended is ignored.
    void adjust(uint32_t voice, float gain, float pan);
    void stop(uint32_t voice);

    // Ends at once whatever plays it: it is about to be destroyed.
    void forget(const assets::Sound& sound);

    // The next samples, left and right taking turns. Many at once go past 1: see limit(). Replaces what is
    // there. Does not allocate.
    void mix(std::span<float> stereo);

    size_t playing() const;

private:
    struct Voice {
        const assets::Sound* sound = nullptr; // null when free
        uint32_t id = 0;
        uint8_t priority = 0;
        bool loop = false;
        bool ending = false;   // free when it reaches the target
        uint64_t position = 0; // in frames, with 32 bits of fraction
        uint64_t step = 0;     // the same, for each frame of output
        std::array<float, 2> gain{};
        std::array<float, 2> target{};
        std::array<float, 2> change{}; // for each frame, while `ramp` lasts
        uint32_t ramp = 0;             // frames until the target

        void go_to(std::array<float, 2> wanted);
        void add_to(std::span<float> stereo);
    };

    Voice* find(uint32_t voice);

    std::array<Voice, kVoices> voices_;
};

// Up to 0.7 nothing changes, and above it the samples press against 1 instead of being cut, which would
// crackle.
void limit(std::span<float> samples);

} // namespace nr::audio
