#pragma once

// Where someone can walk, and how to get from one place to another (docs/ARQUITETURA.md, section 7). The mesh
// comes from the static bodies, exactly as the physics has them. It holds nothing that the World does not
// already say, so it is not part of a snapshot: whoever needs one builds it and keeps it.

#include "core/error.h"
#include "core/math.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nr {
class World;
} // namespace nr

namespace nr::nav {

// Who walks: the same numbers as physics::Character.
struct Walker {
    float radius = 0.3f;
    float height = 1.8f;
    float step_height = 0.4f;
    float max_slope_deg = 50.f;
    bool operator==(const Walker&) const = default;
};

// A place that is sometimes closed, such as a doorway, as a box along the axes. Closing one costs nothing.
struct Gate {
    Vec3 center{0.f};
    Vec3 half_extents{0.5f};
    bool operator==(const Gate&) const = default;
};

inline constexpr size_t kMaxGates = 15;

enum class Reach : uint8_t {
    Nowhere, // the start or the end is far from the ground: no corners
    Partway, // as near as one can get
    Whole,
};

// Which side of the mesh a line is.
enum class EdgeKind : uint8_t { Border, Inside, Gate };

struct Edge {
    Vec3 from{0.f};
    Vec3 to{0.f};
    EdgeKind kind = EdgeKind::Inside;
};

class Mesh {
public:
    // Static bodies exist after the first physics step; before it, and in a World without them, the mesh is
    // empty and leads nowhere. The same bodies always give the same mesh.
    static Result<Mesh> build(const World& world, const Walker& walker, std::span<const Gate> gates = {});

    Mesh();
    ~Mesh();
    Mesh(Mesh&&) noexcept;
    Mesh& operator=(Mesh&&) noexcept;

    // Whether build would give this same mesh now.
    bool fits(const World& world, const Walker& walker, std::span<const Gate> gates = {}) const;

    // From one point on the ground to another, by the shortest way that does not go through the gates in
    // `closed` (bit i is gates[i]). `corners` gets where to turn, without the start and with the end. Points
    // up to 2 m above or below the ground, and half a meter beside it, count as on it. Not from two threads
    // at once.
    Reach path(const Vec3& from, const Vec3& to, uint32_t closed, std::vector<Vec3>& corners) const;

    // The outline of every polygon, for `near shot --nav`. Adds to `edges`.
    void edges(std::vector<Edge>& edges) const;

    size_t polygon_count() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nr::nav
