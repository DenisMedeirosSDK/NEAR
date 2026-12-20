#include "core/arena.h"

namespace nr {
namespace {

constexpr std::align_val_t kBlockAlignment{64}; // cache line

} // namespace

Arena::Arena(size_t capacity, const char* name)
    : data_(static_cast<std::byte*>(::operator new(capacity, kBlockAlignment)))
    , capacity_(capacity)
    , name_(name) {}

Arena::~Arena() {
    ::operator delete(data_, kBlockAlignment);
}

void* Arena::allocate(size_t size, size_t alignment) {
    NR_ASSERT(alignment != 0 && (alignment & (alignment - 1)) == 0, "{}: alignment {} is not a power of two",
              name_, alignment);
    const size_t start = (used_ + alignment - 1) & ~(alignment - 1);
    NR_ASSERT(start + size <= capacity_,
              "{}: out of memory, {} bytes requested with {} of {} in use. Raise the "
              "capacity to at least {}",
              name_, size, used_, capacity_, start + size);
    used_ = start + size;
    if (used_ > high_water_) {
        high_water_ = used_;
    }
    return data_ + start;
}

} // namespace nr
