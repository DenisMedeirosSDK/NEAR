#include "audio/music.h"

#include "core/log.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace nr::audio {
namespace {

constexpr std::chrono::milliseconds kLook{50}; // much less than what is ahead

} // namespace

Music::Music(std::filesystem::path cooked)
    : cooked_(std::move(cooked))
    , ring_(kAheadFrames * 2) {}

Music::~Music() {
    if (thread_.joinable()) {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_one();
        thread_.join();
    }
}

void Music::play(std::string_view asset, float gain) {
    {
        const std::scoped_lock lock(mutex_);
        if (wish_.asset == asset && wish_.gain == gain) {
            return;
        }
        if (wish_.asset != asset) {
            wish_.asset = asset;
            ++wish_.number;
        }
        wish_.gain = gain;
    }
    changed_.notify_one();
}

void Music::again() {
    {
        const std::scoped_lock lock(mutex_);
        ++wish_.number;
    }
    changed_.notify_one();
}

void Music::read_in_background() {
    thread_ = std::thread([this] {
        std::unique_lock lock(mutex_);
        while (!stopping_) {
            lock.unlock();
            fill();
            lock.lock();
            if (!stopping_) {
                changed_.wait_for(lock, kLook);
            }
        }
    });
}

void Music::begin(const Wish& wish) {
    playing_ = wish.number;
    file_.reset();
    next_frame_ = 0;
    level_ = wish.gain;
    if (wish.asset.empty()) {
        return;
    }
    Result<assets::SoundFile> opened = assets::SoundFile::open(cooked_, wish.asset);
    if (!opened) {
        log::warn("audio", "no music: {}", opened.error().to_string());
        return;
    }
    file_ = std::move(*opened);
}

bool Music::read_block(const assets::SoundFile& file) {
    const size_t channels = file.channels();
    samples_.resize(kBlockFrames * channels);
    size_t done = 0;
    while (done < kBlockFrames) {
        const auto count =
            static_cast<size_t>(std::min<uint64_t>(kBlockFrames - done, file.frames() - next_frame_));
        const std::span<int16_t> part = std::span(samples_).subspan(done * channels, count * channels);
        if (const Result<void> read = file.read(next_frame_, part); !read) {
            log::warn("audio", "the music stopped: {}", read.error().to_string());
            return false;
        }
        done += count;
        next_frame_ = (next_frame_ + count) % file.frames();
    }
    return true;
}

void Music::fill() {
    Wish wish;
    {
        const std::scoped_lock lock(mutex_);
        wish = wish_;
    }
    if (!file_ && playing_ != wish.number) {
        begin(wish);
    }
    uint64_t written = written_.load(std::memory_order_relaxed);
    while (file_ && kAheadFrames - (written - taken_.load(std::memory_order_acquire)) >= kBlockFrames) {
        const size_t channels = file_->channels();
        if (!read_block(*file_)) {
            file_.reset(); // until another is asked for
            break;
        }
        const float target = playing_ == wish.number ? wish.gain : 0.f;
        constexpr float kStep = 1.f / static_cast<float>(kFadeFrames);
        for (size_t i = 0; i < kBlockFrames; ++i) {
            const size_t at = static_cast<size_t>((written + i) % kAheadFrames) * 2;
            for (size_t side = 0; side < 2; ++side) {
                const int16_t sample = samples_[i * channels + (channels == 2 ? side : 0)];
                ring_[at + side] = static_cast<float>(sample) * (1.f / 32768.f) * level_;
            }
            level_ += std::clamp(target - level_, -kStep, kStep);
        }
        written += kBlockFrames;
        written_.store(written, std::memory_order_release);
        flowing_.store(true, std::memory_order_release);
        if (playing_ != wish.number && level_ <= 0.f) {
            begin(wish);
        }
    }
    if (!file_) {
        flowing_.store(false, std::memory_order_release);
    }
}

void Music::add_to(std::span<float> stereo, float gain_from, float gain_to) {
    const size_t frames = stereo.size() / 2;
    const uint64_t taken = taken_.load(std::memory_order_relaxed);
    const bool flowing = flowing_.load(std::memory_order_acquire);
    const auto count =
        static_cast<size_t>(std::min<uint64_t>(frames, written_.load(std::memory_order_acquire) - taken));
    const float step = (gain_to - gain_from) / static_cast<float>(std::max<size_t>(frames, 1));
    for (size_t i = 0; i < count; ++i) {
        const size_t at = static_cast<size_t>((taken + i) % kAheadFrames) * 2;
        const float gain = gain_from + step * static_cast<float>(i);
        stereo[i * 2] += ring_[at] * gain;
        stereo[i * 2 + 1] += ring_[at + 1] * gain;
    }
    taken_.store(taken + count, std::memory_order_release);
    if (count < frames && flowing) {
        gaps_.fetch_add(1, std::memory_order_relaxed);
    }
}

} // namespace nr::audio
