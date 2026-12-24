#include "audio/mixer.h"
#include "audio/output.h"
#include "audio/sounds.h"
#include "core/allocation_counter.h"
#include "core/time.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ostream>
#include <span>
#include <thread>
#include <vector>

using namespace nr;
using namespace nr::audio;
using nr::assets::Sound;

namespace {

constexpr float kMiddle = 0.70710678f; // of each side, for a sound in the middle

Sound constant(size_t frames, int16_t value = 8192) {
    return {.channels = 1, .samples = std::vector<int16_t>(frames, value)};
}

// The left side and the right side.
struct Heard {
    std::vector<float> left;
    std::vector<float> right;
};

Heard listen(Mixer& mixer, size_t frames) {
    std::vector<float> stereo(frames * 2, 9.f);
    mixer.mix(stereo);
    Heard heard;
    heard.left.reserve(frames);
    heard.right.reserve(frames);
    for (size_t i = 0; i < frames; ++i) {
        heard.left.push_back(stereo[i * 2]);
        heard.right.push_back(stereo[i * 2 + 1]);
    }
    return heard;
}

} // namespace

TEST_CASE("mixer: silence, and then a sound with its samples, its volume and its end") {
    Mixer mixer;
    CHECK(listen(mixer, 10).left == std::vector<float>(10, 0.f));

    const Sound sound = constant(4);
    mixer.play(1, sound, {.gain = 0.5f});
    CHECK(mixer.playing() == 1);
    const Heard heard = listen(mixer, 6);
    for (size_t i = 0; i < 4; ++i) {
        CHECK(heard.left[i] == doctest::Approx(0.25f * 0.5f * kMiddle));
        CHECK(heard.right[i] == doctest::Approx(heard.left[i]));
    }
    CHECK(heard.left[4] == 0.f);
    CHECK(mixer.playing() == 0);
}

TEST_CASE("mixer: pan moves the sound with the same power, and stereo keeps its sides") {
    const Sound sound = constant(8);
    for (const float pan : {-1.f, -0.4f, 0.f, 0.7f, 1.f}) {
        Mixer mixer;
        mixer.play(1, sound, {.pan = pan});
        const Heard heard = listen(mixer, 1);
        const float power = heard.left[0] * heard.left[0] + heard.right[0] * heard.right[0];
        CHECK(power == doctest::Approx(0.0625f));
        CHECK((heard.right[0] > heard.left[0]) == (pan > 0.f));
    }
    const Sound sides{.channels = 2, .samples = {8192, -4096, 8192, -4096}};
    Mixer mixer;
    mixer.play(1, sides, {});
    const Heard heard = listen(mixer, 3);
    CHECK(heard.left[1] == doctest::Approx(0.25f * kMiddle));
    CHECK(heard.right[1] == doctest::Approx(-0.125f * kMiddle));
    CHECK(heard.left[2] == 0.f);
}

TEST_CASE("mixer: pitch goes through the sound faster or slower, and a loop has no seam") {
    Sound ramp{.channels = 1, .samples = {}};
    for (int i = 0; i < 100; ++i) {
        ramp.samples.push_back(static_cast<int16_t>(i * 100));
    }
    const auto at = [](const Heard& heard, size_t i) { return heard.left[i] / kMiddle * 32768.f; };
    Mixer fast;
    fast.play(1, ramp, {.pitch = 2.f});
    const Heard twice = listen(fast, 60);
    CHECK(at(twice, 10) == doctest::Approx(2000.f));
    CHECK(twice.left[50] == 0.f);
    Mixer slow;
    slow.play(1, ramp, {.pitch = 0.5f});
    CHECK(at(listen(slow, 60), 21) == doctest::Approx(1050.f)); // between two samples

    Sound wave{.channels = 1, .samples = {}};
    for (int i = 0; i < 48; ++i) {
        wave.samples.push_back(static_cast<int16_t>(8000.0 * std::sin(i * 2.0 * 3.14159265358979 / 48.0)));
    }
    Mixer around;
    around.play(1, wave, {.pitch = 1.3f, .loop = true});
    const Heard heard = listen(around, 5000);
    float largest = 0.f;
    for (size_t i = 1; i < heard.left.size(); ++i) {
        largest = std::max(largest, std::abs(heard.left[i] - heard.left[i - 1]));
    }
    CHECK(largest < 0.05f); // of a wave that goes to 0.17
    CHECK(around.playing() == 1);
}

TEST_CASE("mixer: stopping and changing the volume do not click") {
    const Sound sound = constant(48000, 16384);
    Mixer mixer;
    mixer.play(7, sound, {});
    listen(mixer, 100);
    mixer.adjust(7, 0.2f, 0.f);
    const Heard quieter = listen(mixer, 1000);
    CHECK(quieter.left.back() == doctest::Approx(0.5f * 0.2f * kMiddle));
    mixer.stop(7);
    mixer.adjust(7, 1.f, 0.f); // too late
    const Heard ending = listen(mixer, 1000);
    CHECK(ending.left.back() == 0.f);
    CHECK(mixer.playing() == 0);
    for (const std::vector<float>* side : {&quieter.left, &ending.left}) {
        for (size_t i = 1; i < side->size(); ++i) {
            CHECK_MESSAGE(std::abs((*side)[i] - (*side)[i - 1]) < 0.005f, i);
        }
    }
}

TEST_CASE("mixer: with too many sounds the least important gives its place") {
    const Sound sound = constant(48000, 100);
    Mixer mixer;
    for (uint32_t i = 0; i < kVoices; ++i) {
        mixer.play(i + 1, sound, {.gain = 0.5f, .priority = 1});
    }
    CHECK(mixer.playing() == kVoices);
    const float full = listen(mixer, 1).left[0];
    mixer.play(100, sound, {.gain = 1.f, .priority = 0}); // less important than all
    CHECK(listen(mixer, 1).left[0] == doctest::Approx(full));
    mixer.play(101, sound, {.gain = 1.f, .priority = 2});
    CHECK(mixer.playing() == kVoices);
    CHECK(listen(mixer, 1).left[0] > full);
    mixer.play(102, sound, {.gain = 0.6f, .priority = 1}); // louder than one of the same priority
    mixer.stop(102);
    listen(mixer, 1000);
    CHECK(mixer.playing() == kVoices - 1);
}

TEST_CASE("mixer: many loud sounds press against the limit instead of passing it") {
    const Sound sound = constant(100, 32767);
    Mixer mixer;
    for (uint32_t i = 0; i < 20; ++i) {
        mixer.play(i + 1, sound, {});
    }
    std::vector<float> stereo(20);
    mixer.mix(stereo);
    CHECK(stereo[0] > 10.f);
    limit(stereo);
    CHECK(stereo[0] <= 1.f);
    CHECK(stereo[0] > 0.95f);
    std::vector<float> quiet{0.f, 0.3f, -0.7f};
    limit(quiet);
    CHECK(quiet == std::vector<float>{0.f, 0.3f, -0.7f});
}

TEST_CASE("sounds: orders reach the voices, and a replaced sound is freed when nobody plays it") {
    Sounds sounds;
    std::vector<float> out(200);
    const SoundId id = sounds.add(constant(48000));
    const VoiceId voice = sounds.play(id, {});
    CHECK(sounds.playing() == 0); // the audio thread has not seen it yet
    sounds.render(out);
    CHECK(sounds.playing() == 1);
    CHECK(out[0] == doctest::Approx(0.25f * kMiddle));

    sounds.replace(id, constant(48000, 16384));
    sounds.update(); // the old one is still in use
    sounds.render(out);
    CHECK(sounds.playing() == 0);
    sounds.update();
    sounds.play(id, {});
    sounds.stop(voice); // ended long ago: ignored
    sounds.stop({});
    sounds.render(out);
    CHECK(out[0] == doctest::Approx(0.5f * kMiddle));
}

TEST_CASE("sounds: without anyone to render, orders are refused instead of piling up") {
    Sounds sounds;
    const SoundId id = sounds.add(constant(10));
    int accepted = 0;
    for (int i = 0; i < 5000; ++i) {
        accepted += sounds.play(id, {}).id != 0 ? 1 : 0;
    }
    CHECK(accepted == 1024);
    // Replacing needs an order too, and waits for room to send it.
    sounds.replace(id, constant(10));
    std::vector<float> out(100);
    sounds.render(out);
    sounds.update();
    sounds.render(out);
    sounds.update();
    CHECK(sounds.play(id, {}).id != 0);
}

#if NR_ALLOCATION_COUNTER
TEST_CASE("sounds: rendering does not touch the heap") {
    Sounds sounds;
    const SoundId id = sounds.add(constant(500));
    std::vector<float> out(960);
    uint64_t allocations = 0;
    for (int i = 0; i < 200; ++i) {
        sounds.play(id, {.pitch = 1.5f});
        const AllocationCounter counter;
        sounds.render(out);
        allocations += counter.count();
    }
    CHECK(allocations == 0);
}
#endif

TEST_CASE("output: a thread of its own asks for the samples") {
    Sounds sounds;
    const SoundId id = sounds.add(constant(48000));
    const Result<std::unique_ptr<Output>> output = Output::open(sounds, {.pretend = true});
    REQUIRE_MESSAGE(output, (output ? "" : output.error().to_string()));
    CHECK_FALSE((*output)->name().empty());
    const VoiceId voice = sounds.play(id, {.loop = true});
    const auto wait_for = [&](size_t playing) {
        const Stopwatch watch;
        while (sounds.playing() != playing && watch.seconds() < 10.0) {
            // Meanwhile, what a game does: replacing while the other thread reads.
            sounds.replace(sounds.add(constant(10)), constant(20));
            sounds.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return sounds.playing() == playing;
    };
    CHECK(wait_for(1));
    sounds.stop(voice);
    CHECK(wait_for(0));
}
