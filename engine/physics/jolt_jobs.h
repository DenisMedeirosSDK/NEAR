#pragma once

// Internal to engine/physics: Jolt's job system on top of the engine's thread pool, so the process has one
// pool (docs/ARQUITETURA.md, section 7).

#include "physics/jolt.h"

namespace nr {
class JobSystem;
}

namespace nr::physics {

class JoltJobs final : public JPH::JobSystemWithBarrier {
public:
    JoltJobs(nr::JobSystem& jobs, uint32_t max_jobs, uint32_t max_barriers);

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
    JPH::FixedSizeFreeList<Job> pool_;
};

} // namespace nr::physics
