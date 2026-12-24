#include "render/ranges.h"
#include "sim/rng.h"

#include <doctest/doctest.h>

#include <ostream>
#include <utility>
#include <vector>

using nr::render::Ranges;

TEST_CASE("ranges: what is given back is used again, joined with its neighbors") {
    Ranges ranges(10);
    CHECK(ranges.take(4) == 0u);
    CHECK(ranges.take(3) == 4u);
    CHECK(ranges.take(3) == 7u);
    CHECK_FALSE(ranges.take(1));
    ranges.give_back(0, 4);
    ranges.give_back(7, 3);
    CHECK_FALSE(ranges.take(5)); // 7 are free, but apart
    ranges.give_back(4, 3);
    CHECK(ranges.taken() == 0);
    CHECK(ranges.take(10) == 0u);
}

TEST_CASE("ranges: no two owners share a place, in any order") {
    nr::Rng rng(7);
    Ranges ranges(200);
    std::vector<std::pair<uint32_t, uint32_t>> owned;
    std::vector<bool> taken(200, false);
    for (int step = 0; step < 5000; ++step) {
        if (rng.range(0, 1) == 0 && !owned.empty()) {
            const auto at = static_cast<size_t>(rng.range(0, static_cast<int32_t>(owned.size()) - 1));
            const auto [first, count] = owned[at];
            ranges.give_back(first, count);
            for (uint32_t i = first; i < first + count; ++i) {
                taken[i] = false;
            }
            owned.erase(owned.begin() + static_cast<std::ptrdiff_t>(at));
        } else if (const auto count = static_cast<uint32_t>(rng.range(1, 20));
                   const std::optional<uint32_t> first = ranges.take(count)) {
            bool free = true;
            for (uint32_t i = *first; i < *first + count; ++i) {
                free = free && !taken[i];
                taken[i] = true;
            }
            REQUIRE(free);
            owned.emplace_back(*first, count);
        }
    }
}
