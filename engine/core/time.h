#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace nr {

// Real time, for measuring and pacing frames. The simulation never reads it: it counts ticks.
class Stopwatch {
public:
    Stopwatch()
        : start_(Clock::now()) {}

    void restart() { start_ = Clock::now(); }

    double seconds() const { return std::chrono::duration<double>(Clock::now() - start_).count(); }

    double milliseconds() const { return seconds() * 1000.0; }

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point start_;
};

// Turns real frame time into fixed simulation ticks (docs/OTIMIZACOES.md, section 9). Runs at most max_ticks
// per frame: past that the game slows down instead of freezing (the spiral of death), and the time left
// behind is reported so the caller can log it.
class FixedStep {
public:
    struct Advance {
        uint32_t ticks = 0;
        double dropped_seconds = 0.0; // real time the simulation gave up on in this frame
    };

    explicit FixedStep(double tick_seconds = 1.0 / 60.0, uint32_t max_ticks = 4)
        : tick_(tick_seconds)
        , max_ticks_(max_ticks) {}

    // Adds the real time of one frame and says how many ticks to run now.
    Advance advance(double frame_seconds) {
        accumulator_ += std::max(frame_seconds, 0.0);
        Advance result;
        while (accumulator_ >= tick_ && result.ticks < max_ticks_) {
            accumulator_ -= tick_;
            ++result.ticks;
        }
        if (accumulator_ >= tick_) {
            const double kept = std::fmod(accumulator_, tick_);
            result.dropped_seconds = accumulator_ - kept;
            accumulator_ = kept;
        }
        return result;
    }

    // Fraction of the next tick already elapsed, in 0..1: how far to interpolate between the last two states.
    double alpha() const { return accumulator_ / tick_; }

    // Real time until the next tick is due.
    double until_next_tick() const { return tick_ - accumulator_; }

    double tick_seconds() const { return tick_; }

private:
    double tick_;
    double accumulator_ = 0.0;
    uint32_t max_ticks_;
};

} // namespace nr
