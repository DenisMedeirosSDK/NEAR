#include "audio/sounds.h"

#include "core/assert.h"
#include "core/log.h"

#include <algorithm>
#include <utility>

namespace nr::audio {

Sounds::Sounds(Music* music)
    : music_(music) {}

Sounds::~Sounds() = default;

bool Sounds::send(const Order& order) {
    const uint64_t sent = sent_.load(std::memory_order_relaxed);
    if (sent - done_.load(std::memory_order_acquire) >= kOrders) {
        if (!late_) {
            log::warn("audio", "the audio thread is {} orders late; sounds are being skipped", kOrders);
        }
        late_ = true;
        return false;
    }
    late_ = false;
    orders_[sent % kOrders] = order;
    sent_.store(sent + 1, std::memory_order_release);
    return true;
}

SoundId Sounds::add(assets::Sound sound) {
    sounds_.push_back(std::make_unique<const assets::Sound>(std::move(sound)));
    return {static_cast<uint32_t>(sounds_.size() - 1)};
}

void Sounds::replace(SoundId id, assets::Sound sound) {
    NR_ASSERT(id.index < sounds_.size(), "sound {} of {}", id.index, sounds_.size());
    std::unique_ptr<const assets::Sound> old =
        std::exchange(sounds_[id.index], std::make_unique<const assets::Sound>(std::move(sound)));
    const assets::Sound* gone = old.get();
    retired_.push_back({.sound = std::move(old), .after = UINT64_MAX}); // until the order is sent
    if (send({.kind = Order::Kind::Forget, .sound = gone})) {
        retired_.back().after = sent_.load(std::memory_order_relaxed);
    }
}

VoiceId Sounds::play(SoundId sound, const Play& how) {
    NR_ASSERT(sound.index < sounds_.size(), "sound {} of {}", sound.index, sounds_.size());
    const uint32_t voice = last_voice_ + 1 != 0 ? last_voice_ + 1 : 1;
    if (!send({.kind = Order::Kind::Play, .voice = voice, .sound = sounds_[sound.index].get(), .how = how})) {
        return {};
    }
    last_voice_ = voice;
    return {voice};
}

void Sounds::adjust(VoiceId voice, float gain, float pan) {
    if (voice.id != 0) {
        send({.kind = Order::Kind::Adjust, .voice = voice.id, .how = {.gain = gain, .pan = pan}});
    }
}

void Sounds::stop(VoiceId voice) {
    if (voice.id != 0) {
        send({.kind = Order::Kind::Stop, .voice = voice.id});
    }
}

void Sounds::set_volumes(const Volumes& volumes) {
    effects_volume_.store(volumes.master * volumes.effects, std::memory_order_relaxed);
    music_volume_.store(volumes.master * volumes.music, std::memory_order_relaxed);
}

void Sounds::update() {
    for (Retired& retired : retired_) {
        if (retired.after == UINT64_MAX &&
            send({.kind = Order::Kind::Forget, .sound = retired.sound.get()})) {
            retired.after = sent_.load(std::memory_order_relaxed);
        }
    }
    const uint64_t done = done_.load(std::memory_order_acquire);
    std::erase_if(retired_, [&](const Retired& retired) { return retired.after <= done; });
}

void Sounds::render(std::span<float> stereo) {
    const uint64_t sent = sent_.load(std::memory_order_acquire);
    uint64_t done = done_.load(std::memory_order_relaxed);
    for (; done != sent; ++done) {
        const Order& order = orders_[done % kOrders];
        switch (order.kind) {
        case Order::Kind::Play:
            mixer_.play(order.voice, *order.sound, order.how);
            break;
        case Order::Kind::Adjust:
            mixer_.adjust(order.voice, order.how.gain, order.how.pan);
            break;
        case Order::Kind::Stop:
            mixer_.stop(order.voice);
            break;
        case Order::Kind::Forget:
            mixer_.forget(*order.sound);
            break;
        }
    }
    done_.store(done, std::memory_order_release);
    mixer_.mix(stereo);
    // From the volume there was to the one there is along the block, to not click.
    const float effects = effects_volume_.load(std::memory_order_relaxed);
    const float step = (effects - effects_now_) / static_cast<float>(std::max<size_t>(stereo.size() / 2, 1));
    for (size_t frame = 0; frame < stereo.size() / 2; ++frame) {
        const float volume = effects_now_ + step * static_cast<float>(frame);
        stereo[frame * 2] *= volume;
        stereo[frame * 2 + 1] *= volume;
    }
    effects_now_ = effects;
    const float music = music_volume_.load(std::memory_order_relaxed);
    if (music_ != nullptr) {
        music_->add_to(stereo, music_now_, music);
    }
    music_now_ = music;
    limit(stereo);
    playing_.store(mixer_.playing(), std::memory_order_relaxed);
}

} // namespace nr::audio
