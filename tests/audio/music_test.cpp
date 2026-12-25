#include "assets/cooked.h"
#include "audio/music.h"
#include "audio/output.h"
#include "audio/sounds.h"
#include "core/allocation_counter.h"
#include "core/file.h"
#include "core/time.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace nr;
using namespace nr::audio;
using nr::assets::Sound;
using nr::assets::SoundFile;

namespace {

// Cooked files, as near cook leaves them.
struct Records {
    TempDir temp;
    std::filesystem::path folder = temp / "cooked";

    void add(const std::string& name, const Sound& sound) const {
        REQUIRE(write_atomic(assets::cooked_path(folder, name), assets::write_cooked(sound, {})));
    }
};

// Goes around in `frames`, so that a wave of it has no end.
Sound wave(size_t frames, uint32_t channels = 1) {
    Sound sound{.channels = channels, .samples = {}};
    for (size_t i = 0; i < frames; ++i) {
        const double angle =
            static_cast<double>(i) * 10.0 * 2.0 * 3.14159265358979 / static_cast<double>(frames);
        const auto sample = static_cast<int16_t>(10000.0 * std::sin(angle));
        sound.samples.push_back(sample);
        if (channels == 2) {
            sound.samples.push_back(static_cast<int16_t>(-sample));
        }
    }
    return sound;
}

// The left side of the next frames, a block of a loudspeaker at a time.
std::vector<float> listen(Music& music, Sounds& sounds, size_t frames) {
    std::vector<float> left;
    left.reserve(frames);
    std::vector<float> block(960);
    while (left.size() < frames) {
        music.fill();
        sounds.render(block);
        for (size_t i = 0; i < block.size() && left.size() < frames; i += 2) {
            left.push_back(block[i]);
        }
    }
    return left;
}

float largest_step(const std::vector<float>& samples) {
    float largest = 0.f;
    for (size_t i = 1; i < samples.size(); ++i) {
        largest = std::max(largest, std::abs(samples[i] - samples[i - 1]));
    }
    return largest;
}

} // namespace

TEST_CASE("music: repeats without a seam, sample by sample") {
    const Records records;
    const Sound sound = wave(7001); // not a multiple of anything
    records.add("music/a.wav", sound);
    Music music(records.folder);
    Sounds sounds(&music);
    music.play("music/a.wav", 0.5f);
    const std::vector<float> heard = listen(music, sounds, 30000);
    size_t wrong = 0;
    for (size_t i = 0; i < heard.size(); ++i) {
        const float expected = static_cast<float>(sound.samples[i % 7001]) / 32768.f * 0.5f;
        wrong += std::abs(heard[i] - expected) > 1e-6f ? 1 : 0;
    }
    CHECK(wrong == 0);
    CHECK(music.gaps() == 0);
}

TEST_CASE("music: another one begins when this one has faded, and silence too") {
    const Records records;
    records.add("music/a.wav", wave(48000));
    records.add("music/b.wav", {.channels = 1, .samples = std::vector<int16_t>(48000, 3277)});
    Music music(records.folder);
    Sounds sounds(&music);
    music.play("music/a.wav", 1.f);
    listen(music, sounds, 4800);
    music.play("music/b.wav", 0.5f);
    music.play("music/b.wav", 0.5f); // asking again changes nothing
    const std::vector<float> change = listen(music, sounds, Music::kAheadFrames + Music::kFadeFrames + 9600);
    CHECK(change.back() == doctest::Approx(0.05f).epsilon(0.001));
    music.play("music/b.wav", 1.f); // only louder
    const std::vector<float> louder = listen(music, sounds, Music::kAheadFrames + Music::kFadeFrames);
    CHECK(louder.back() == doctest::Approx(0.1f).epsilon(0.001));
    CHECK(largest_step(louder) < 0.001f);
    music.play("", 1.f);
    const std::vector<float> ending = listen(music, sounds, Music::kAheadFrames + Music::kFadeFrames + 9600);
    CHECK(ending.back() == 0.f);
    CHECK(largest_step(ending) < 0.001f);
    CHECK(music.gaps() == 0);
}

TEST_CASE("music: a file that is missing, or that goes away, is silence") {
    const Records records;
    Music music(records.folder);
    Sounds sounds(&music);
    music.play("music/none.wav", 1.f);
    CHECK(listen(music, sounds, 1000).back() == 0.f);
    records.add("music/a.wav", {.channels = 1, .samples = std::vector<int16_t>(48000, 3277)});
    music.play("music/a.wav", 1.f);
    CHECK(listen(music, sounds, 1000).back() == doctest::Approx(0.1f).epsilon(0.001));
    // Not kept open, so near cook can write it again.
    REQUIRE(std::filesystem::remove(assets::cooked_path(records.folder, "music/a.wav")));
    CHECK(listen(music, sounds, 48000).back() == 0.f);
}

TEST_CASE("music: the disk being slow is silence and not waiting") {
    const Records records;
    records.add("music/a.wav", {.channels = 2, .samples = std::vector<int16_t>(96000, 3277)});
    Music music(records.folder);
    Sounds sounds(&music);
    music.play("music/a.wav", 1.f);
    std::vector<float> block(960);
    sounds.render(block); // nobody has read anything
    CHECK(block[0] == 0.f);
    CHECK(music.gaps() == 0); // it has not begun
    music.fill();
    for (size_t i = 0; i < Music::kAheadFrames / 480; ++i) {
        sounds.render(block);
    }
    CHECK(block.back() > 0.09f);
    CHECK(music.gaps() == 0);
#if NR_ALLOCATION_COUNTER
    const AllocationCounter counter;
#endif
    sounds.render(block);
#if NR_ALLOCATION_COUNTER
    CHECK(counter.count() == 0);
#endif
    CHECK(block.back() == 0.f);
    CHECK(music.gaps() == 1);
}

TEST_CASE("sounds: each volume reaches only what it is of") {
    const Records records;
    records.add("music/a.wav", {.channels = 1, .samples = std::vector<int16_t>(48000, 3277)});
    Music music(records.folder);
    Sounds sounds(&music);
    const SoundId effect = sounds.add({.channels = 1, .samples = std::vector<int16_t>(48000, 6554)});
    const auto heard = [&](const Volumes& volumes) {
        sounds.set_volumes(volumes);
        listen(music, sounds, 480);
        return listen(music, sounds, 480).back();
    };
    music.play("music/a.wav", 1.f);
    CHECK(heard({}) == doctest::Approx(0.1f).epsilon(0.001));
    CHECK(heard({.master = 0.5f}) == doctest::Approx(0.05f).epsilon(0.001));
    CHECK(heard({.effects = 0.f}) == doctest::Approx(0.1f).epsilon(0.001));
    sounds.play(effect, {.pan = -1.f, .loop = true});
    CHECK(heard({}) == doctest::Approx(0.3f).epsilon(0.001));
    CHECK(heard({.music = 0.f}) == doctest::Approx(0.2f).epsilon(0.001));
    CHECK(heard({.master = 0.5f, .effects = 0.5f}) == doctest::Approx(0.1f).epsilon(0.001));
    sounds.set_volumes({.master = 0.f});
    CHECK(largest_step(listen(music, sounds, 480)) < 0.001f); // on the way, without a click
    CHECK(heard({.master = 0.f}) == 0.f);
}

TEST_CASE("music: a thread reads while another plays") {
    const Records records;
    records.add("music/a.wav", {.channels = 1, .samples = std::vector<int16_t>(24000, 3277)});
    records.add("music/b.wav", wave(24000, 2));
    Music music(records.folder);
    Sounds sounds(&music);
    const Result<std::unique_ptr<Output>> output = Output::open(sounds, {.pretend = true});
    REQUIRE(output);
    music.read_in_background();
    const Stopwatch watch;
    for (int i = 0; watch.seconds() < 1.0; ++i) {
        music.play(i % 2 == 0 ? "music/a.wav" : "music/b.wav", 0.5f);
        if (i % 5 == 0) {
            music.again();
        }
        sounds.set_volumes({.master = 0.5f + 0.1f * static_cast<float>(i % 5)});
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

TEST_CASE("assets: a cooked sound is read in parts, and what is not one is refused") {
    const Records records;
    const Sound sound = wave(1000, 2);
    records.add("music/a.wav", sound);
    const Result<SoundFile> file = SoundFile::open(records.folder, "music/a.wav");
    REQUIRE_MESSAGE(file, (file ? "" : file.error().to_string()));
    CHECK(file->channels() == 2);
    CHECK(file->frames() == 1000);
    std::vector<int16_t> part(200);
    REQUIRE(file->read(900, part));
    CHECK(std::equal(part.begin(), part.end(), sound.samples.begin() + 1800));
    CHECK_FALSE(file->read(901, part));

    const std::filesystem::path path = assets::cooked_path(records.folder, "music/a.wav");
    std::vector<std::byte> bytes = *read_bytes(path);
    bytes.pop_back();
    REQUIRE(write_atomic(path, bytes));
    const Result<SoundFile> cut = SoundFile::open(records.folder, "music/a.wav");
    REQUIRE_FALSE(cut);
    CHECK(cut.error().to_string().contains("near.py cook"));
    REQUIRE(write_atomic(path, assets::write_cooked(assets::Texture{}, {})));
    CHECK_FALSE(SoundFile::open(records.folder, "music/a.wav"));
    CHECK_FALSE(SoundFile::open(records.folder, "music/none.wav"));
}
