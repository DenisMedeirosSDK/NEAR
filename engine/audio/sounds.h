#pragma once

// The sounds of the game: loads them, and tells the audio thread what to play. One thread, the game's, calls
// everything but render(), and another, the audio's, calls render(). Neither ever waits for the other.
//
//   Sounds sounds;
//   Result<std::unique_ptr<Output>> output = Output::open(sounds); // from here on it is heard
//   SoundId push = sounds.add(load_sound(...));
//   sounds.play(push, {.gain = 0.5f});

#include "assets/sound.h"
#include "audio/mixer.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nr::audio {

struct SoundId {
    uint32_t index = UINT32_MAX;
};

// A sound that was started. 0 is none, and every call ignores it, as it does what has ended.
struct VoiceId {
    uint32_t id = 0;
};

class Sounds {
public:
    Sounds();
    ~Sounds();
    Sounds(const Sounds&) = delete;
    Sounds& operator=(const Sounds&) = delete;

    SoundId add(assets::Sound sound);
    // The id now means another sound. Whatever played the old one stops.
    void replace(SoundId id, assets::Sound sound);

    // None when the audio thread is so late that there is no room for another order.
    VoiceId play(SoundId sound, const Play& how);
    void adjust(VoiceId voice, float gain, float pan);
    void stop(VoiceId voice);

    // Once per frame: frees the sounds that were replaced and nobody plays any more.
    void update();

    // How many were playing at the end of the last render().
    size_t playing() const { return playing_.load(std::memory_order_relaxed); }

    // The next samples, left and right taking turns. Only the audio thread, or whoever stands for it in a
    // test. Does not allocate or wait.
    void render(std::span<float> stereo);

private:
    struct Order {
        enum class Kind : uint8_t { Play, Adjust, Stop, Forget };

        Kind kind = Kind::Play;
        uint32_t voice = 0;
        const assets::Sound* sound = nullptr;
        Play how;
    };

    // Free once render() has carried out `after` orders.
    struct Retired {
        std::unique_ptr<const assets::Sound> sound;
        uint64_t after = 0;
    };

    static constexpr size_t kOrders = 1024;

    bool send(const Order& order);

    std::vector<std::unique_ptr<const assets::Sound>> sounds_;
    std::vector<Retired> retired_;
    uint32_t last_voice_ = 0;
    bool late_ = false;

    // A ring: the game writes at sent_ and the audio thread reads at done_. Both only grow.
    std::array<Order, kOrders> orders_;
    std::atomic<uint64_t> sent_ = 0;
    std::atomic<uint64_t> done_ = 0;
    std::atomic<size_t> playing_ = 0;

    Mixer mixer_; // of the audio thread
};

} // namespace nr::audio
