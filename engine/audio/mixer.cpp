#include "audio/mixer.h"

#include "core/assert.h"
#include "core/math.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace nr::audio {
namespace {

constexpr uint32_t kRampFrames = assets::kSoundRate / 200; // 5 ms
constexpr double kOneFrame = 4294967296.0;                 // of Voice::position
constexpr float kMaxPitch = 16.f;

// Equal power: as loud in the middle as at the sides.
std::array<float, 2> gains(float gain, float pan) {
    const float angle = (std::clamp(pan, -1.f, 1.f) + 1.f) * kPi / 4.f;
    return {gain * std::cos(angle), gain * std::sin(angle)};
}

// Many sounds at once go past 1. Up to the knee nothing changes, and above it they press against 1 instead of
// being cut, which would crackle.
float limited(float sample) {
    constexpr float kKnee = 0.7f;
    const float size = std::abs(sample);
    if (size <= kKnee) {
        return sample;
    }
    return std::copysign(kKnee + (1.f - kKnee) * std::tanh((size - kKnee) / (1.f - kKnee)), sample);
}

} // namespace

void Mixer::Voice::go_to(std::array<float, 2> wanted) {
    target = wanted;
    ramp = kRampFrames;
    for (size_t side = 0; side < 2; ++side) {
        change[side] = (target[side] - gain[side]) / static_cast<float>(kRampFrames);
    }
}

void Mixer::Voice::add_to(std::span<float> stereo) {
    constexpr float kScale = 1.f / 32768.f;
    const std::span<const int16_t> samples = sound->samples;
    const size_t channels = sound->channels;
    const uint64_t frames = sound->frames();
    const uint64_t end = frames << 32;
    for (size_t i = 0; i + 1 < stereo.size(); i += 2) {
        if (position >= end) {
            if (!loop) {
                sound = nullptr;
                return;
            }
            position %= end;
        }
        const auto frame = static_cast<size_t>(position >> 32);
        // Past the last frame there is silence, or the start again.
        const size_t next = frame + 1 < frames ? frame + 1 : 0;
        const float next_weight = frame + 1 < frames || loop ? 1.f : 0.f;
        const float between =
            static_cast<float>(position & 0xffffffffu) * static_cast<float>(1.0 / kOneFrame);
        for (size_t side = 0; side < 2; ++side) {
            const size_t channel = channels == 2 ? side : 0;
            const auto a = static_cast<float>(samples[frame * channels + channel]);
            const float b = static_cast<float>(samples[next * channels + channel]) * next_weight;
            stereo[i + side] += (a + (b - a) * between) * kScale * gain[side];
        }
        position += step;
        if (ramp > 0) {
            --ramp;
            for (size_t side = 0; side < 2; ++side) {
                gain[side] = ramp == 0 ? target[side] : gain[side] + change[side];
            }
            if (ramp == 0 && ending) {
                sound = nullptr;
                return;
            }
        }
    }
}

Mixer::Voice* Mixer::find(uint32_t voice) {
    const auto found =
        std::ranges::find_if(voices_, [&](const Voice& v) { return v.sound != nullptr && v.id == voice; });
    return found != voices_.end() ? &*found : nullptr;
}

void Mixer::play(uint32_t voice, const assets::Sound& sound, const Play& how) {
    if (sound.samples.empty()) {
        return;
    }
    NR_ASSERT(std::isfinite(how.gain) && how.gain >= 0.f && how.pitch > 0.f,
              "a sound needs a gain of 0 or more and a pitch above 0, got {} and {}", how.gain, how.pitch);
    const auto importance = [](const Voice& v) {
        return std::tuple(v.sound != nullptr, !v.ending, v.priority, std::max(v.target[0], v.target[1]));
    };
    Voice next{.sound = &sound,
               .id = voice,
               .priority = how.priority,
               .loop = how.loop,
               .step = static_cast<uint64_t>(static_cast<double>(std::min(how.pitch, kMaxPitch)) * kOneFrame),
               .gain = gains(how.gain, how.pan)};
    next.target = next.gain;
    Voice& least = *std::ranges::min_element(voices_, {}, importance);
    if (importance(least) < importance(next)) {
        least = next;
    }
}

void Mixer::adjust(uint32_t voice, float gain, float pan) {
    if (Voice* found = find(voice); found != nullptr && !found->ending) {
        found->go_to(gains(gain, pan));
    }
}

void Mixer::stop(uint32_t voice) {
    if (Voice* found = find(voice); found != nullptr && !found->ending) {
        found->go_to({0.f, 0.f});
        found->ending = true;
    }
}

void Mixer::forget(const assets::Sound& sound) {
    for (Voice& voice : voices_) {
        if (voice.sound == &sound) {
            voice.sound = nullptr;
        }
    }
}

void Mixer::mix(std::span<float> stereo) {
    std::ranges::fill(stereo, 0.f);
    for (Voice& voice : voices_) {
        if (voice.sound != nullptr) {
            voice.add_to(stereo);
        }
    }
    for (float& sample : stereo) {
        sample = limited(sample);
    }
}

size_t Mixer::playing() const {
    return static_cast<size_t>(
        std::ranges::count_if(voices_, [](const Voice& voice) { return voice.sound != nullptr; }));
}

} // namespace nr::audio
