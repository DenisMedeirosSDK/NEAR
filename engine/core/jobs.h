#pragma once

#include "core/assert.h"

#include <cstdint>
#include <memory>
#include <type_traits>

namespace enki {
class TaskScheduler;
}

namespace nr {

// One pool of threads for the whole process (enkiTS). Owned by the app and passed by reference; Jolt uses it
// too.
//
// Rules (docs/OTIMIZACOES.md, section 3):
//  - parallelize inside a system, not systems against each other;
//  - each call writes only to its own range of indices, so results do not depend on the number of threads;
//  - batches of at least 50 to 100 microseconds of work.
class JobSystem {
public:
    // worker_threads = 0 runs everything on the calling thread.
    explicit JobSystem(uint32_t worker_threads = default_worker_count());
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    // Workers plus the calling thread. Every thread index passed to a job is below this number.
    uint32_t thread_count() const;

    static uint32_t default_worker_count();

    // Calls fn(begin, end, thread_index) for disjoint ranges that cover [0, count), and returns when all are
    // done. The calling thread works too. Safe to nest. Does not allocate.
    template <class Fn>
    void parallel_for(uint32_t count, uint32_t min_batch, Fn&& fn) {
        static_assert(std::is_invocable_v<Fn&, uint32_t, uint32_t, uint32_t>,
                      "fn must accept (uint32_t begin, uint32_t end, uint32_t thread_index)");
        NR_ASSERT(min_batch > 0, "min_batch must be at least 1");
        run(count, min_batch, &invoke<std::remove_reference_t<Fn>>, &fn);
    }

    // Runs fn(data) on some thread, without waiting: for libraries with their own job graph (Jolt). The
    // caller tracks completion. With no worker threads, or when every task slot is busy, fn runs right here,
    // so it must be fine to call from inside the caller. Safe to call from any thread of the pool.
    void submit(void (*fn)(void* data), void* data);

private:
    using RangeFn = void (*)(void* context, uint32_t begin, uint32_t end, uint32_t thread_index);

    template <class Fn>
    static void invoke(void* context, uint32_t begin, uint32_t end, uint32_t thread_index) {
        (*static_cast<Fn*>(context))(begin, end, thread_index);
    }

    void run(uint32_t count, uint32_t min_batch, RangeFn fn, void* context);

    struct Slots;

    std::unique_ptr<enki::TaskScheduler> scheduler_;
    std::unique_ptr<Slots> slots_;
};

} // namespace nr
