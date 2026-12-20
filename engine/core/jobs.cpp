#include "core/jobs.h"

#include "core/profile.h"

#include <TaskScheduler.h>

#include <algorithm>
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

void name_worker(uint32_t thread_index) {
    const std::string name = std::format("worker {}", thread_index);
    profiler::set_thread_name(name.c_str());
}

} // namespace

JobSystem::JobSystem(uint32_t worker_threads)
    : scheduler_(std::make_unique<enki::TaskScheduler>()) {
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
    // The calling thread also works, so one fewer than the hardware offers.
    return std::max(1u, std::thread::hardware_concurrency()) - 1;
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
