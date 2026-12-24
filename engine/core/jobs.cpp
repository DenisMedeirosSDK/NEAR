#include "core/jobs.h"

#include "core/profile.h"

#include <TaskScheduler.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <string>
#include <thread>

namespace nr {
namespace {

class RangeTask final : public enki::ITaskSet {
public:
    RangeTask(uint32_t count, uint32_t min_batch, void (*fn)(void*, uint32_t, uint32_t, uint32_t),
              void* context)
        : ITaskSet(count, min_batch)
        , fn_(fn)
        , context_(context) {}

    void ExecuteRange(enki::TaskSetPartition range, uint32_t thread_index) override {
        NR_ZONE("job");
        fn_(context_, range.start, range.end, thread_index);
    }

private:
    void (*fn_)(void*, uint32_t, uint32_t, uint32_t);
    void* context_;
};

// One fire-and-forget task. enkiTS keeps a task until it reports complete, so a slot is reused only when it
// is both released by its last run and complete.
class SubmitTask final : public enki::ITaskSet {
public:
    std::atomic<bool> claimed{false};
    void (*fn)(void*) = nullptr;
    void* data = nullptr;

    void ExecuteRange(enki::TaskSetPartition, uint32_t) override {
        NR_ZONE("job");
        fn(data);
        claimed.store(false, std::memory_order_release);
    }
};

void name_worker(uint32_t thread_index) {
    const std::string name = std::format("worker {}", thread_index);
    profiler::set_thread_name(name.c_str());
}

} // namespace

struct JobSystem::Slots {
    // Enough for Jolt's busiest step; more in flight than this run on the submitting thread.
    std::array<SubmitTask, 1024> tasks;
    std::atomic<uint32_t> next{0};
};

JobSystem::JobSystem(uint32_t worker_threads)
    : scheduler_(std::make_unique<enki::TaskScheduler>())
    , slots_(std::make_unique<Slots>()) {
    enki::TaskSchedulerConfig config;
    config.numTaskThreadsToCreate = worker_threads;
    config.profilerCallbacks.threadStart = name_worker;
    scheduler_->Initialize(config);
}

JobSystem::~JobSystem() {
    scheduler_->WaitforAllAndShutdown();
}

uint32_t JobSystem::thread_count() const {
    return scheduler_->GetNumTaskThreads();
}

uint32_t JobSystem::default_worker_count() {
    // The calling thread also works, so one fewer. More than 8 make a tick slower: waking them costs more
    // than they do. many_bodies on 14 cores: 1.80 ms with 1 thread, 0.82 with 8, 1.07 with 14, 3.53 with 28.
    return std::clamp(std::thread::hardware_concurrency(), 1u, 8u) - 1;
}

void JobSystem::submit(void (*fn)(void* data), void* data) {
    if (thread_count() == 1) {
        fn(data);
        return;
    }
    const uint32_t start = slots_->next.fetch_add(1, std::memory_order_relaxed);
    for (uint32_t i = 0; i < 64; ++i) {
        SubmitTask& task = slots_->tasks[(start + i) % slots_->tasks.size()];
        bool expected = false;
        if (!task.claimed.compare_exchange_strong(expected, true, std::memory_order_acquire)) {
            continue;
        }
        if (!task.GetIsComplete()) {
            task.claimed.store(false, std::memory_order_release); // still finishing its last run
            continue;
        }
        task.fn = fn;
        task.data = data;
        scheduler_->AddTaskSetToPipe(&task);
        return;
    }
    fn(data);
}

void JobSystem::run(uint32_t count, uint32_t min_batch, RangeFn fn, void* context) {
    if (count == 0) {
        return;
    }
    if (count <= min_batch || thread_count() == 1) {
        fn(context, 0, count, scheduler_->GetThreadNum());
        return;
    }
    RangeTask task(count, min_batch, fn, context);
    scheduler_->AddTaskSetToPipe(&task);
    scheduler_->WaitforTask(&task);
}

} // namespace nr
