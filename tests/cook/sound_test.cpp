#include "assets/cooked.h"
#include "assets/sound.h"
#include "cook/cook.h"
#include "cook/sound.h"
#include "core/file.h"
#include "data/binary.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <ostream>
#include <string_view>
#include <vector>

using namespace nr;
using nr::assets::Sound;

namespace {

// A wave of 440 Hz for a tenth of a second, as other programs write it.
std::vector<std::byte> wave_file(uint32_t rate, uint16_t channels, uint16_t bits) {
    const uint32_t frames = rate / 10;
    const auto frame = static_cast<uint16_t>(channels * bits / 8);
    data::BinaryWriter out;
    const auto tag = [&](std::string_view text) { out.raw(text.data(), text.size()); };
    tag("RIFF");
    out.pod(36 + frames * frame);
    tag("WAVEfmt ");
    out.pod(uint32_t{16});
    out.pod(static_cast<uint16_t>(bits == 32 ? 3 : 1)); // 32 bits are floats
    out.pod(channels);
    out.pod(rate);
    out.pod(rate * frame);
    out.pod(frame);
    out.pod(bits);
    tag("data");
    out.pod(frames * frame);
    for (uint32_t i = 0; i < frames; ++i) {
        const double wave = 0.5 * std::sin(i * 440.0 * 2.0 * 3.14159265358979 / rate);
        for (uint16_t channel = 0; channel < channels; ++channel) {
            const double sample = channel == 0 ? wave : -wave;
            if (bits == 32) {
                out.pod(static_cast<float>(sample));
            } else if (bits == 24) {
                const auto value = static_cast<int32_t>(sample * 8388607.0);
                out.raw(&value, 3);
            } else {
                out.pod(static_cast<int16_t>(sample * 32767.0));
            }
        }
    }
    return std::move(out.bytes);
}

} // namespace

TEST_CASE("cook: a sound of any rate and sample size becomes the mixer's") {
    struct Case {
        uint32_t rate;
        uint16_t channels;
        uint16_t bits;
    };

    for (const Case& c : {Case{48000, 1, 16}, Case{44100, 1, 16}, Case{22050, 2, 24}, Case{96000, 2, 32}}) {
        CAPTURE(c.rate);
        const Result<Sound> sound = cook::read_sound(wave_file(c.rate, c.channels, c.bits));
        REQUIRE_MESSAGE(sound, (sound ? "" : sound.error().to_string()));
        CHECK(sound->channels == c.channels);
        CHECK(std::abs(static_cast<int>(sound->frames()) - 4800) <= 2);
        // As loud as it was, and with as many waves.
        double power = 0.0;
        int crossings = 0;
        for (size_t i = 1; i < sound->frames(); ++i) {
            const int16_t before = sound->samples[(i - 1) * c.channels];
            const int16_t now = sound->samples[i * c.channels];
            power += static_cast<double>(now) * now;
            crossings += (before < 0) != (now < 0) ? 1 : 0;
        }
        const double loudness = std::sqrt(power / static_cast<double>(sound->frames())) / 32768.0;
        CHECK(loudness == doctest::Approx(0.5 / std::sqrt(2.0)).epsilon(0.02));
        CHECK(std::abs(crossings - 88) <= 1);
        if (c.channels == 2) {
            // One side is the other upside down; changing the rate rounds each a little.
            CHECK(std::abs(sound->samples[4000] + sound->samples[4001]) <= 16);
        }
    }
}

TEST_CASE("cook: a sound goes through the cooked file, and what is not one is refused") {
    const TempDir temp;
    const std::filesystem::path assets = temp / "assets";
    const std::filesystem::path output = temp / "cooked";
    const Sound sound{.channels = 2, .samples = {1, -2, 300, -400, 32767, -32768}};
    REQUIRE(write_atomic(assets / "sounds/push.wav", assets::encode_wav(sound)));
    const Result<cook::Report> report = cook::cook(assets, output);
    REQUIRE(report);
    CHECK(report->cooked == std::vector<std::string>{"sounds/push.wav"});
    const Result<Sound> loaded = assets::load_sound(output, "sounds/push.wav");
    REQUIRE_MESSAGE(loaded, (loaded ? "" : loaded.error().to_string()));
    CHECK(*loaded == sound);
    const Result<assets::Texture> texture = assets::load_texture(output, "sounds/push.wav");
    REQUIRE_FALSE(texture);
    CHECK(texture.error().to_string().contains("it is a sound"));

    REQUIRE(write_text_atomic(assets / "sounds/bad.wav", "not a sound"));
    const Result<cook::Report> bad = cook::cook(assets, output);
    REQUIRE(bad);
    CHECK(bad->current == 1);
    REQUIRE(bad->errors.size() == 1);
    CHECK(bad->errors[0].to_string().contains("bad.wav"));
}
