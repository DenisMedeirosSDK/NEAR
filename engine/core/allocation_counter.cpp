#include "core/allocation_counter.h"

#include <cstddef>
#include <cstdlib>
#include <new>

namespace nr {
namespace {

thread_local uint64_t t_allocations = 0;

} // namespace

uint64_t allocations_on_this_thread() { return t_allocations; }

} // namespace nr

#if NR_ALLOCATION_COUNTER

// Replacing the global operator new. It is linked in because tests and apps call allocations_on_this_thread(),
// which lives in this same file.
namespace {

void* allocate(std::size_t size, std::size_t alignment) {
    ++nr::t_allocations;
    if (size == 0) {
        size = 1;
    }
#ifdef _WIN32
    void* p = alignment > alignof(std::max_align_t) ? _aligned_malloc(size, alignment) : std::malloc(size);
#else
    void* p = alignment > alignof(std::max_align_t) ? std::aligned_alloc(alignment, (size + alignment - 1) &
                                                                                         ~(alignment - 1))
                                                    : std::malloc(size);
#endif
    return p;
}

void release(void* p, std::size_t alignment) noexcept {
#ifdef _WIN32
    if (alignment > alignof(std::max_align_t)) {
        _aligned_free(p);
        return;
    }
#endif
    (void)alignment;
    std::free(p);
}

void* allocate_or_throw(std::size_t size, std::size_t alignment) {
    void* p = allocate(size, alignment);
    if (!p) {
        throw std::bad_alloc();
    }
    return p;
}

constexpr std::size_t kDefault = alignof(std::max_align_t);

} // namespace

// NOLINTBEGIN(misc-new-delete-overloads)
void* operator new(std::size_t size) { return allocate_or_throw(size, kDefault); }
void* operator new[](std::size_t size) { return allocate_or_throw(size, kDefault); }
void* operator new(std::size_t size, std::align_val_t a) { return allocate_or_throw(size, std::size_t(a)); }
void* operator new[](std::size_t size, std::align_val_t a) { return allocate_or_throw(size, std::size_t(a)); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return allocate(size, kDefault); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return allocate(size, kDefault); }
void* operator new(std::size_t size, std::align_val_t a, const std::nothrow_t&) noexcept {
    return allocate(size, std::size_t(a));
}
void* operator new[](std::size_t size, std::align_val_t a, const std::nothrow_t&) noexcept {
    return allocate(size, std::size_t(a));
}

void operator delete(void* p) noexcept { release(p, kDefault); }
void operator delete[](void* p) noexcept { release(p, kDefault); }
void operator delete(void* p, std::size_t) noexcept { release(p, kDefault); }
void operator delete[](void* p, std::size_t) noexcept { release(p, kDefault); }
void operator delete(void* p, std::align_val_t a) noexcept { release(p, std::size_t(a)); }
void operator delete[](void* p, std::align_val_t a) noexcept { release(p, std::size_t(a)); }
void operator delete(void* p, std::size_t, std::align_val_t a) noexcept { release(p, std::size_t(a)); }
void operator delete[](void* p, std::size_t, std::align_val_t a) noexcept { release(p, std::size_t(a)); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p, kDefault); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p, kDefault); }
void operator delete(void* p, std::align_val_t a, const std::nothrow_t&) noexcept { release(p, std::size_t(a)); }
void operator delete[](void* p, std::align_val_t a, const std::nothrow_t&) noexcept {
    release(p, std::size_t(a));
}
// NOLINTEND(misc-new-delete-overloads)

#endif
