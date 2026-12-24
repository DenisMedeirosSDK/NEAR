#include "physics/jolt_jobs.h"

#include "core/assert.h"
#include "core/jobs.h"

#include <thread>

namespace nr::physics {

JoltJobs::JoltJobs(nr::JobSystem& jobs, uint32_t max_jobs, uint32_t max_barriers)
    : JPH::JobSystemWithBarrier(max_barriers)
    , jobs_(jobs) {
    pool_.Init(max_jobs, max_jobs);
}

JoltJobs::~JoltJobs() {
    while (queued_.load(std::memory_order_acquire) != 0) {
        std::this_thread::yield();
    }
}

int JoltJobs::GetMaxConcurrency() const {
    return static_cast<int>(jobs_.thread_count());
}

JPH::JobSystem::JobHandle JoltJobs::CreateJob(const char* name, JPH::ColorArg color,
                                              const JobFunction& function, JPH::uint32 dependencies) {
    JPH::uint32 index = pool_.ConstructObject(name, color, this, function, dependencies);
    // Full: other threads are finishing jobs, which frees slots. Same as Jolt's own thread pool.
    while (index == decltype(pool_)::cInvalidObjectIndex) {
        std::this_thread::yield();
        index = pool_.ConstructObject(name, color, this, function, dependencies);
    }
    Job* job = &pool_.Get(index);
    JobHandle handle(job); // holds a reference until the caller drops it
    if (dependencies == 0) {
        QueueJob(job);
    }
    return handle;
}

void JoltJobs::CreateJobs(const char* name, JPH::ColorArg color, const JobFunction& function, JobHandle* out,
                          JPH::uint32 count, JPH::uint32 dependencies) {
    for (JPH::uint32 i = 0; i < count; ++i) {
        out[i] = CreateJob(name, color, function, dependencies);
    }
}

void JoltJobs::QueueJob(Job* job) {
    job->AddRef(); // released by run, after the job executed
    queued_.fetch_add(1, std::memory_order_relaxed);
    jobs_.submit(&JoltJobs::run, job);
}

void JoltJobs::QueueJobs(Job** jobs, JPH::uint count) {
    for (JPH::uint i = 0; i < count; ++i) {
        QueueJob(jobs[i]);
    }
}

void JoltJobs::FreeJob(Job* job) {
    pool_.DestructObject(job);
}

void JoltJobs::run(void* job) {
    auto* typed = static_cast<Job*>(job);
    auto* self = static_cast<JoltJobs*>(typed->GetJobSystem());
    typed->Execute(); // does nothing if a barrier already ran it
    typed->Release();
    self->queued_.fetch_sub(1, std::memory_order_release); // last: the destructor may be waiting for it
}

} // namespace nr::physics
