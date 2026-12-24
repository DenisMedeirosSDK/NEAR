#pragma once

// Internal to engine/render: which parts of a buffer are taken, in units of whatever it holds.

#include <cstdint>
#include <optional>
#include <vector>

namespace nr::render {

class Ranges {
public:
    explicit Ranges(uint32_t capacity)
        : capacity_(capacity)
        , free_{{.first = 0, .count = capacity}} {}

    // The first place where `count` fit together, or none.
    std::optional<uint32_t> take(uint32_t count);
    // Exactly what take() gave.
    void give_back(uint32_t first, uint32_t count);

    uint32_t capacity() const { return capacity_; }

    uint32_t taken() const { return taken_; }

private:
    struct Range {
        uint32_t first = 0;
        uint32_t count = 0;
    };

    uint32_t capacity_;
    uint32_t taken_ = 0;
    std::vector<Range> free_; // in order, never touching each other
};

} // namespace nr::render
