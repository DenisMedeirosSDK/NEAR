#pragma once

// Internal to engine/render: which shadows of lamps to draw, and where. The scene is seen from each lamp, on
// a square tile of one big picture of depths: a spot takes one tile, and a light to every side takes six,
// like the faces of a cube. No player's camera changes them, so one tile serves every view, and it stays as
// it is until something moves within the reach of the light.

#include "core/error.h"
#include "render/frame.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace nr::render {

inline constexpr uint32_t kShadowAtlasSize = 4096;
inline constexpr uint32_t kShadowTileSize = 512;
inline constexpr uint32_t kShadowTiles =
    (kShadowAtlasSize / kShadowTileSize) * (kShadowAtlasSize / kShadowTileSize);
// Around the edge of a tile, what is just outside the light's cone or the cube's face, so that soft edges do
// not read the tile next to it.
inline constexpr uint32_t kShadowBorder = 6;

struct ShadowTile {
    Camera camera;
    assets::Sphere reach;
    uint32_t place = 0; // in the atlas: by row, then column
    bool redraw = false;
};

class ShadowCache {
public:
    // Decides the tiles of this frame. `bounds` are the spheres of frame.instances in the world, and
    // `geometry` changes when a mesh does. What is to be redrawn must be: the next plan counts on it.
    Result<void> plan(const Frame& frame, std::span<const assets::Sphere> bounds, uint64_t geometry);

    // Of every light with a shadow, in the order of the lights.
    std::span<const ShadowTile> tiles() const { return tiles_; }

    struct OfLight {
        uint32_t first = 0; // in tiles()
        uint32_t count = 0; // 0, 1 or 6
    };

    // For each light of the frame.
    std::span<const OfLight> of_lights() const { return of_lights_; }

private:
    // What is drawn in the atlas.
    struct Drawn {
        uint64_t hash = 0; // of the light and of everything it reaches
        uint32_t count = 0;
        std::array<uint32_t, 6> places{};
        bool used = false; // by this frame
    };

    std::vector<Drawn> drawn_;
    std::vector<ShadowTile> tiles_;
    std::vector<OfLight> of_lights_;
    std::vector<uint64_t> hashes_;
    std::vector<uint32_t> free_;
};

} // namespace nr::render
