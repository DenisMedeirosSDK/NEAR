#include "core/allocation_counter.h"
#include "core/hash.h"
#include "core/jobs.h"
#include "core/profile.h"

#include <doctest/doctest.h>

#include <atomic>
#include <cmath>
#include <span>
#include <thread>
#include <vector>

namespace {

// Something that costs a little and whose result depends on the index only.
float work(uint32_t i) {
    float value = static_cast<float>(i);
    for (int k = 0; k < 50; ++k) {
        value = std::sqrt(value * 1.0001f + static_cast<float>(k));
    }
    return value;
}

uint64_t run_and_hash(nr::JobSystem& jobs, uint32_t count) {
    std::vector<float> results(count);
    jobs.parallel_for(count, 64, [&](uint32_t begin, uint32_t end, uint32_t) {
        for (uint32_t i = begin; i < end; ++i) {
            results[i] = work(i);
        }
    });
    return nr::hash_bytes(std::as_bytes(std::span(results)));
}

} // namespace

TEST_CASE("jobs: every index runs exactly once, on a valid thread") {
    nr::JobSystem jobs(4);
    CHECK(jobs.thread_count() == 5);
    std::vector<std::atomic<int>> hits(10'000);
    std::atomic<bool> bad_thread = false;
    jobs.parallel_for(10'000, 16, [&](uint32_t begin, uint32_t end, uint32_t thread) {
        if (thread >= jobs.thread_count()) {
            bad_thread = true;
        }
        for (uint32_t i = begin; i < end; ++i) {
            hits[i].fetch_add(1);
        }
    });
    CHECK_FALSE(bad_thread);
    for (const auto& hit : hits) {
        REQUIRE(hit.load() == 1);
    }
}

TEST_CASE("jobs: the result is the same with 1 and with many threads") {
    nr::JobSystem single(0);
    nr::JobSystem many(7);
    const uint64_t expected = run_and_hash(single, 50'000);
    for (int round = 0; round < 5; ++round) {
        CHECK(run_and_hash(many, 50'000) == expected);
    }
}

TEST_CASE("jobs: nested calls and empty ranges work") {
    nr::JobSystem jobs(3);
    std::atomic<int> total = 0;
    jobs.parallel_for(8, 1, [&](uint32_t begin, uint32_t end, uint32_t) {
        for (uint32_t i = begin; i < end; ++i) {
            jobs.parallel_for(100, 10,
                              [&](uint32_t b, uint32_t e, uint32_t) { total += static_cast<int>(e - b); });
        }
    });
    CHECK(total == 800);
    jobs.parallel_for(0, 1, [&](uint32_t, uint32_t, uint32_t) { total = -1; });
    CHECK(total == 800);
}

#if NR_ALLOCATION_COUNTER
TEST_CASE("jobs: parallel_for does not allocate on the calling thread") {
    nr::JobSystem jobs(3);
    std::vector<float> results(4096);
    const nr::AllocationCounter counter;
    jobs.parallel_for(4096, 64, [&](uint32_t begin, uint32_t end, uint32_t) {
        for (uint32_t i = begin; i < end; ++i) {
            results[i] = work(i);
        }
    });
    CHECK(counter.count() == 0);
}
#endif

TEST_CASE("profiler: zones cost nothing and do nothing until started") {
    CHECK_FALSE(nr::profiler::active());
    NR_ZONE("test zone");
    NR_FRAME_MARK();
    nr::profiler::set_thread_name("test"); // used to crash before start()
}

#if NR_PROFILE
// Skipped by default: Tracy takes about 10 s to shut down. Run with: near_tests --no-skip -tc="profiler*"
TEST_CASE("profiler: starts, records zones from workers and stops" * doctest::skip()) {
    nr::profiler::start();
    CHECK(nr::profiler::active());
    {
        nr::JobSystem jobs(2);
        jobs.parallel_for(1000, 10, [](uint32_t, uint32_t, uint32_t) { NR_ZONE("inner"); });
        NR_FRAME_MARK();
    }
    nr::profiler::stop();
    CHECK_FALSE(nr::profiler::active());
}
#endif

TEST_CASE("jobs: submit runs every task once, from any thread, with or without workers") {
    for (const uint32_t workers : {0u, 3u}) {
        nr::JobSystem jobs(workers);

        struct Shared {
            nr::JobSystem* jobs;
            std::atomic<int> runs{0};
        } shared{&jobs};

        // Each task submits one more from wherever it runs: 2000 in all, more than the slots, so slots are
        // reused.
        auto task = +[](void* data) {
            auto* s = static_cast<Shared*>(data);
            s->runs.fetch_add(1);
            s->jobs->submit(+[](void* d) { static_cast<Shared*>(d)->runs.fetch_add(1); }, s);
        };
        for (int i = 0; i < 1000; ++i) {
            jobs.submit(task, &shared);
        }
        while (shared.runs.load() < 2000) {
            std::this_thread::yield();
        }
        CHECK(shared.runs.load() == 2000);
    }
}
