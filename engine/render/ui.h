#pragma once

// Flat triangles over the frame, as plain data: what engine/ui makes of a document and the debug interface of
// its windows. Drawn after tone mapping, in the order of the list.

#include "core/math.h"

#include <cstdint>
#include <vector>

namespace nr::render {

struct TextureId {
    uint32_t index = 0; // none, which is white

    bool operator==(const TextureId&) const = default;
};

// Mirrors the structure in shaders/ui.slang.
struct UiVertex {
    Vec2 position{0.f}; // in pixels of the frame, from the top left
    Vec2 uv{0.f};
    uint32_t color = 0xffffffff; // sRGB with straight alpha; red in the lowest byte
};

// In pixels of the frame. What is outside is not drawn.
struct UiClip {
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;

    bool operator==(const UiClip&) const = default;
};

struct UiDraw {
    UiClip clip;
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    TextureId texture;
};

struct UiLayer {
    std::vector<UiVertex> vertices;
    std::vector<uint32_t> indices; // into `vertices`, from its start
    std::vector<UiDraw> draws;

    // Keeps the memory for the next frame.
    void clear() {
        vertices.clear();
        indices.clear();
        draws.clear();
    }
};

} // namespace nr::render
