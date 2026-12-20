#pragma once

#include "core/assert.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace nr {

// Linear allocator for temporary data: allocating is a pointer bump, freeing is reset() for everything at
// once. Typical use: one arena per frame or per tick, reset at the start. Capacity is fixed; running out is a
// bug reported by NR_ASSERT with the numbers needed to resize it.
class Arena {
public:
    explicit Arena(size_t capacity, const char* name = "arena");
    ~Arena();
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    void* allocate(size_t size, size_t alignment = alignof(std::max_align_t));

    // Only for types without a destructor: the arena never runs destructors.
    template <class T, class... Args>
    T* make(Args&&... args) {
        static_assert(std::is_trivially_destructible_v<T>, "Arena never runs destructors");
        return ::new (allocate(sizeof(T), alignof(T))) T(std::forward<Args>(args)...);
    }

    // Default-initialized: trivial types keep whatever bytes were there.
    template <class T>
    std::span<T> make_array(size_t count) {
        static_assert(std::is_trivially_destructible_v<T>, "Arena never runs destructors");
        T* data = static_cast<T*>(allocate(sizeof(T) * count, alignof(T)));
        std::uninitialized_default_construct_n(data, count);
        return {data, count};
    }

    void reset() { used_ = 0; }

    // Position to return to with rewind(); frees everything allocated after it.
    size_t mark() const { return used_; }

    void rewind(size_t mark) {
        NR_ASSERT(mark <= used_, "{}: rewind to {} is past the current position {}", name_, mark, used_);
        used_ = mark;
    }

    size_t used() const { return used_; }

    size_t capacity() const { return capacity_; }

    // Largest use since creation: the number to size the capacity with.
    size_t high_water() const { return high_water_; }

private:
    std::byte* data_ = nullptr;
    size_t capacity_ = 0;
    size_t used_ = 0;
    size_t high_water_ = 0;
    const char* name_;
};

// Returns the arena to where it was when the scope began.
class ArenaScope {
public:
    explicit ArenaScope(Arena& arena)
        : arena_(arena)
        , mark_(arena.mark()) {}

    ~ArenaScope() { arena_.rewind(mark_); }

    ArenaScope(const ArenaScope&) = delete;
    ArenaScope& operator=(const ArenaScope&) = delete;

private:
    Arena& arena_;
    size_t mark_;
};

} // namespace nr
