#include "render/ranges.h"

#include "core/assert.h"

#include <algorithm>

namespace nr::render {

std::optional<uint32_t> Ranges::take(uint32_t count) {
    const auto range = std::ranges::find_if(free_, [&](const Range& r) { return r.count >= count; });
    if (count == 0 || range == free_.end()) {
        return std::nullopt;
    }
    const uint32_t first = range->first;
    range->first += count;
    range->count -= count;
    if (range->count == 0) {
        free_.erase(range);
    }
    taken_ += count;
    return first;
}

void Ranges::give_back(uint32_t first, uint32_t count) {
    NR_ASSERT(count > 0 && count <= taken_ && first <= capacity_ - count, "{} from {} were never taken",
              count, first);
    auto after = std::ranges::lower_bound(free_, first, {}, &Range::first);
    NR_ASSERT(after == free_.end() || first + count <= after->first, "{} from {} are already free", count,
              first);
    after = free_.insert(after, {.first = first, .count = count});
    if (after + 1 != free_.end() && first + count == (after + 1)->first) {
        after->count += (after + 1)->count;
        free_.erase(after + 1);
    }
    if (after != free_.begin() && (after - 1)->first + (after - 1)->count == first) {
        (after - 1)->count += after->count;
        free_.erase(after);
    }
    taken_ -= count;
}

} // namespace nr::render
