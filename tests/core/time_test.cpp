#include "core/time.h"

#include <doctest/doctest.h>

using namespace nr;

TEST_CASE("time: fixed step turns real time into whole ticks and keeps the rest") {
    FixedStep step(0.25, 4);
    CHECK(step.advance(0.1).ticks == 0);
    CHECK(step.advance(0.2).ticks == 1); // 0.3 s: one tick, 0.05 s left
    CHECK(step.alpha() == doctest::Approx(0.2));
    CHECK(step.until_next_tick() == doctest::Approx(0.2));
    const FixedStep::Advance advance = step.advance(0.5);
    CHECK(advance.ticks == 2);
    CHECK(advance.dropped_seconds == 0.0);
    CHECK(step.advance(-1.0).ticks == 0); // a clock going backwards adds nothing
}

TEST_CASE("time: a long frame runs at most the tick limit and reports the time it skipped") {
    FixedStep step(0.25, 4);
    const FixedStep::Advance advance = step.advance(2.1); // 8 ticks due
    CHECK(advance.ticks == 4);
    CHECK(advance.dropped_seconds == doctest::Approx(1.0));
    CHECK(step.alpha() == doctest::Approx(0.4)); // the fraction of a tick is kept
    CHECK(step.advance(0.0).ticks == 0);         // and nothing piles up for the next frames
}
