#pragma once

// Internal to engine/physics: Jolt's job system on top of the engine's thread pool, so the process has one
// pool (docs/ARQUITETURA.md, section 7).

#include "physics/jolt.h"

#include <atomic>
#include <cstdint>

namespace nr {
class JobSystem;
}

namespace nr::physics {

class JoltJobs final : public JPH::JobSystemWithBarrier {
public:
    JoltJobs(nr::JobSystem& jobs, uint32_t max_jobs, uint32_t max_barriers);
    // Waits for the workers to go through what was queued.
    ~JoltJobs() override;

    int GetMaxConcurrency() const override;
    JobHandle CreateJob(const char* name, JPH::ColorArg color, const JobFunction& function,
                        JPH::uint32 dependencies) override;
    void CreateJobs(const char* name, JPH::ColorArg color, const JobFunction& function, JobHandle* out,
                    JPH::uint32 count, JPH::uint32 dependencies) override;

protected:
    void QueueJob(Job* job) override;
    void QueueJobs(Job** jobs, JPH::uint count) override;
    void FreeJob(Job* job) override;

private:
    static void run(void* job);

    nr::JobSystem& jobs_;
    // Queued to the workers and not yet gone through. Jolt's update can end before them: the thread that
    // waits on a barrier runs its jobs too, and leaves their copies in the queue, still pointing into pool_.
    std::atomic<uint32_t> queued_{0};
    JPH::FixedSizeFreeList<Job> pool_;
};

} // namespace nr::physics
