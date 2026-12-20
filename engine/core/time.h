#pragma once

#include <chrono>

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

} // namespace nr
