#pragma once

#include <cstdint>

// Counts calls to operator new on the current thread, to prove that code which runs every tick does not
// allocate:
//
//   nr::AllocationCounter counter;
//   update_doors(world);
//   NR_ASSERT(counter.count() == 0, "update_doors allocated {} times", counter.count());
//
// Only in builds with NR_ALLOCATION_COUNTER (not in ship, nor with sanitizers, which replace operator new
// themselves). Direct calls to malloc are not counted.

namespace nr {

uint64_t allocations_on_this_thread();

class AllocationCounter {
public:
    AllocationCounter()
        : start_(allocations_on_this_thread()) {}

    uint64_t count() const { return allocations_on_this_thread() - start_; }

private:
    uint64_t start_;
};

} // namespace nr
