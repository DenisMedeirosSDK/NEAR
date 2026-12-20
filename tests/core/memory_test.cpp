#include "core/allocation_counter.h"
#include "core/arena.h"
#include "support/death.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

TEST_CASE("arena: allocations are aligned and reset frees everything") {
    nr::Arena arena(1024);
    const auto* a = static_cast<const std::byte*>(arena.allocate(3, 1));
    const auto* b = static_cast<const std::byte*>(arena.allocate(8, 64));
    CHECK(reinterpret_cast<std::uintptr_t>(b) % 64 == 0);
    CHECK(b > a);

    struct Point {
        float x, y;
    };

    const Point* p = arena.make<Point>(1.f, 2.f);
    CHECK(p->y == 2.f);
    CHECK(arena.make_array<int>(10).size() == 10);

    const size_t used = arena.used();
    arena.reset();
    CHECK(arena.used() == 0);
    CHECK(arena.high_water() == used);
}

TEST_CASE("arena: a scope returns the arena to where it began") {
    nr::Arena arena(256);
    arena.allocate(16);
    {
        const nr::ArenaScope scope(arena);
        arena.allocate(100);
        CHECK(arena.used() > 100);
    }
    CHECK(arena.used() == 16);
}

#if NR_ASSERTS
TEST_CASE("arena: running out is reported with the capacity it needs") {
    const auto outcome = death::run("arena_overflow");
    CHECK(outcome.exit_code == nr::kAssertExitCode);
    CHECK(outcome.output.contains("frame: out of memory, 100 bytes requested with 32 of 64 in use. Raise the "
                                  "capacity to at least 132"));
}
#endif

#if NR_ALLOCATION_COUNTER
TEST_CASE("allocation counter: counts heap allocations on this thread") {
    // A new followed by delete may be removed by the optimizer, so the memory must be used.
    nr::AllocationCounter counter;
    std::vector<int> values;
    values.reserve(100);
    CHECK(counter.count() == 1);
    values.reserve(1000); // grows: one more
    values.push_back(7);
    CHECK(counter.count() == 2);
    CHECK(values.front() == 7);
}

TEST_CASE("allocation counter: the arena does not touch the heap after creation") {
    nr::Arena arena(4096);
    const nr::AllocationCounter counter;
    for (int i = 0; i < 100; ++i) {
        arena.make_array<float>(8);
    }
    arena.reset();
    CHECK(counter.count() == 0);
}
#endif
