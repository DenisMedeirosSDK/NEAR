#pragma once

// Music, read from the disk while it plays, around and around. Three threads meet here, and only the first
// two may wait for each other: the game asks, a thread of its own reads ahead (fill), and the audio thread
// takes.

#include "assets/cooked.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace nr::audio {

class Music {
public:
    // How much is read ahead: what the disk may take, and how late a change is heard.
    static constexpr size_t kAheadFrames = assets::kSoundRate * 4 / 10;
    static constexpr size_t kFadeFrames = assets::kSoundRate / 2;

    // `cooked` is the folder where near cook puts the assets.
    explicit Music(std::filesystem::path cooked);
    ~Music();
    Music(const Music&) = delete;
    Music& operator=(const Music&) = delete;

    // The game. What was playing fades out, and then this one begins; empty is silence. The one that is
    // already playing goes on, with this gain. One that cannot be read is told in the log.
    void play(std::string_view asset, float gain);
    // From the start, because its file changed.
    void again();
    // From now on a thread reads. Without it, whoever renders calls fill(), and then nothing depends on time.
    void read_in_background();

    // Reads until there is enough ahead.
    void fill();

    // The audio thread. Adds what is next to `stereo`, with a gain that goes from one to the other. Does not
    // wait for the disk: what is not there yet is silence.
    void add_to(std::span<float> stereo, float gain_from, float gain_to);

    // Times that the disk was too slow.
    uint32_t gaps() const { return gaps_.load(std::memory_order_relaxed); }

private:
    struct Wish {
        std::string asset;
        float gain = 1.f;
        uint32_t number = 0; // another one for each start
    };

    static constexpr size_t kBlockFrames = 1200; // read at once

    void begin(const Wish& wish);
    bool read_block(const assets::SoundFile& file);

    std::filesystem::path cooked_;

    std::mutex mutex_; // of the next four
    std::condition_variable changed_;
    Wish wish_;
    bool stopping_ = false;

    // Of who fills.
    std::optional<assets::SoundFile> file_;
    uint32_t playing_ = 0; // the number of the wish
    uint64_t next_frame_ = 0;
    float level_ = 0.f;
    std::vector<int16_t> samples_;

    // A ring of stereo frames: who fills writes at written_ and the audio thread reads at taken_. Both only
    // grow.
    std::vector<float> ring_;
    std::atomic<uint64_t> written_ = 0;
    std::atomic<uint64_t> taken_ = 0;
    std::atomic<bool> flowing_ = false; // running out of samples is a gap
    std::atomic<uint32_t> gaps_ = 0;

    std::thread thread_;
};

} // namespace nr::audio
