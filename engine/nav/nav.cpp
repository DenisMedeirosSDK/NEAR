#include "nav/nav.h"

#include "core/log.h"
#include "physics/physics.h"
#include "sim/world.h"

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace nr::nav {

namespace {

// Cells of the grid that Recast works on. Smaller follows the walls better and takes longer.
constexpr float kCell = 0.15f;
constexpr float kCellHeight = 0.05f;
constexpr int kMostCells = 2048;  // along a side; larger places get larger cells
constexpr int kMostLayers = 8000; // Recast keeps heights in 13 bits
// Kept from the walls, beyond the radius: who turns at a corner must not scrape it.
constexpr float kMargin = 0.1f;
constexpr int kCorners = DT_VERTS_PER_POLYGON;
constexpr int kMostNodes = 2048;
constexpr int kMostPolygons = 256; // in one path
constexpr int kMostTurns = 64;
constexpr std::array<float, 3> kReach = {0.5f, 2.f, 0.5f};

constexpr unsigned short kOpenGround = 1;

constexpr unsigned short gate_flag(size_t gate) {
    return static_cast<unsigned short>(1u << (gate + 1));
}

// Areas of the mesh: gate i is 1 + i, and the rest is RC_WALKABLE_AREA.
constexpr unsigned char gate_area(size_t gate) {
    return static_cast<unsigned char>(gate + 1);
}

class Log final : public rcContext {
protected:
    void doLog(rcLogCategory category, const char* text, int length) override {
        if (category != RC_LOG_PROGRESS) {
            log::warn("nav", "recast: {}", std::string_view(text, static_cast<size_t>(length)));
        }
    }
};

template <auto Free>
struct With {
    template <class T>
    void operator()(T* what) const {
        Free(what);
    }
};
template <class T, auto Free>
using Owned = std::unique_ptr<T, With<Free>>;

Vec3 to_vec(const float* v) {
    return {v[0], v[1], v[2]};
}

struct Grid {
    Vec3 low{0.f};
    Vec3 high{0.f};
    float cell = kCell;
    float cell_height = kCellHeight;
    int width = 0;
    int depth = 0;
};

Grid grid_for(std::span<const Vec3> corners) {
    Grid grid;
    grid.low = corners.front();
    grid.high = corners.front();
    for (const Vec3& corner : corners) {
        grid.low = glm::min(grid.low, corner);
        grid.high = glm::max(grid.high, corner);
    }
    const Vec3 size = grid.high - grid.low;
    grid.cell = std::max(kCell, std::max(size.x, size.z) / static_cast<float>(kMostCells));
    grid.cell_height = std::max(kCellHeight, size.y / static_cast<float>(kMostLayers));
    rcCalcGridSize(&grid.low.x, &grid.high.x, grid.cell, &grid.width, &grid.depth);
    return grid;
}

// The ground as polygons with at most kCorners corners each, and their heights in detail.
struct Ground {
    Owned<rcPolyMesh, rcFreePolyMesh> polygons;
    Owned<rcPolyMeshDetail, rcFreePolyMeshDetail> detail;
};

Result<Ground> ground_of(std::span<const Vec3> corners, const Grid& grid, const Walker& walker,
                         std::span<const Gate> gates) {
    Log context;
    const auto cells = [&](float meters) { return static_cast<int>(std::ceil(meters / grid.cell)); };
    const int height = static_cast<int>(std::ceil(walker.height / grid.cell_height));
    const int climb = static_cast<int>(std::floor(walker.step_height / grid.cell_height));
    const float radius = walker.radius + kMargin;

    const Owned<rcHeightfield, rcFreeHeightField> solid(rcAllocHeightfield());
    if (!rcCreateHeightfield(&context, *solid, grid.width, grid.depth, &grid.low.x, &grid.high.x, grid.cell,
                             grid.cell_height)) {
        return fail("could not make the grid of the navigation mesh, {}x{} cells", grid.width, grid.depth);
    }
    std::vector<int> indices(corners.size());
    for (size_t i = 0; i < indices.size(); ++i) {
        indices[i] = static_cast<int>(i);
    }
    const auto triangles = static_cast<int>(corners.size() / 3);
    std::vector<unsigned char> areas(corners.size() / 3, RC_NULL_AREA);
    rcMarkWalkableTriangles(&context, walker.max_slope_deg, &corners.front().x,
                            static_cast<int>(corners.size()), indices.data(), triangles, areas.data());
    if (!rcRasterizeTriangles(&context, &corners.front().x, static_cast<int>(corners.size()), indices.data(),
                              areas.data(), triangles, *solid, climb)) {
        return fail("could not put {} triangles in the navigation grid", triangles);
    }
    rcFilterLowHangingWalkableObstacles(&context, climb, *solid);
    rcFilterLedgeSpans(&context, height, climb, *solid);
    rcFilterWalkableLowHeightSpans(&context, height, *solid);

    const Owned<rcCompactHeightfield, rcFreeCompactHeightfield> open(rcAllocCompactHeightfield());
    if (!rcBuildCompactHeightfield(&context, height, climb, *solid, *open) ||
        !rcErodeWalkableArea(&context, cells(radius), *open)) {
        return fail("could not find the open space of the navigation grid");
    }
    for (size_t i = 0; i < gates.size(); ++i) {
        // Who is stopped by it stops before it.
        const Vec3 around = gates[i].half_extents + Vec3(radius, walker.step_height, radius);
        const Vec3 low = gates[i].center - around;
        const Vec3 high = gates[i].center + around;
        rcMarkBoxArea(&context, &low.x, &high.x, gate_area(i), *open);
    }
    if (!rcBuildDistanceField(&context, *open) || !rcBuildRegions(&context, *open, 0, 16, 400)) {
        return fail("could not divide the navigation grid in regions");
    }
    const Owned<rcContourSet, rcFreeContourSet> contours(rcAllocContourSet());
    Ground ground{Owned<rcPolyMesh, rcFreePolyMesh>(rcAllocPolyMesh()),
                  Owned<rcPolyMeshDetail, rcFreePolyMeshDetail>(rcAllocPolyMeshDetail())};
    if (!rcBuildContours(&context, *open, 1.3f, cells(12.f), *contours) ||
        !rcBuildPolyMesh(&context, *contours, kCorners, *ground.polygons) ||
        !rcBuildPolyMeshDetail(&context, *ground.polygons, *open, grid.cell * 6.f, grid.cell_height,
                               *ground.detail)) {
        return fail("could not make the polygons of the navigation mesh");
    }
    return ground;
}

} // namespace

struct Mesh::Impl {
    uint64_t signature = 0;
    Walker walker;
    std::vector<Gate> gates;
    // Null when there is no ground.
    Owned<dtNavMesh, dtFreeNavMesh> mesh;
    Owned<dtNavMeshQuery, dtFreeNavMeshQuery> query;

    // The only tile there is.
    const dtMeshTile* tile() const { return mesh != nullptr ? std::as_const(*mesh).getTile(0) : nullptr; }
};

Mesh::Mesh() = default;
Mesh::~Mesh() = default;
Mesh::Mesh(Mesh&&) noexcept = default;
Mesh& Mesh::operator=(Mesh&&) noexcept = default;

Result<Mesh> Mesh::build(const World& world, const Walker& walker, std::span<const Gate> gates) {
    if (gates.size() > kMaxGates) {
        return fail("the navigation mesh has {} gates; the most is {}", gates.size(), kMaxGates);
    }
    Mesh built;
    built.impl_ = std::make_unique<Impl>();
    Impl& impl = *built.impl_;
    impl.signature = physics::static_signature(world);
    impl.walker = walker;
    impl.gates.assign(gates.begin(), gates.end());

    std::vector<Vec3> corners;
    physics::static_triangles(world, corners);
    if (corners.empty()) {
        return built;
    }
    const Grid grid = grid_for(corners);
    const Result<Ground> ground = ground_of(corners, grid, walker, gates);
    if (!ground) {
        return std::unexpected(ground.error());
    }
    rcPolyMesh& polygons = *ground->polygons;
    if (polygons.npolys == 0) {
        return built; // bodies, but nowhere to stand
    }
    for (int i = 0; i < polygons.npolys; ++i) {
        const size_t area = polygons.areas[i];
        polygons.flags[i] = area >= 1 && area <= gates.size() ? gate_flag(area - 1) : kOpenGround;
    }

    dtNavMeshCreateParams params{};
    params.verts = polygons.verts;
    params.vertCount = polygons.nverts;
    params.polys = polygons.polys;
    params.polyFlags = polygons.flags;
    params.polyAreas = polygons.areas;
    params.polyCount = polygons.npolys;
    params.nvp = polygons.nvp;
    params.detailMeshes = ground->detail->meshes;
    params.detailVerts = ground->detail->verts;
    params.detailVertsCount = ground->detail->nverts;
    params.detailTris = ground->detail->tris;
    params.detailTriCount = ground->detail->ntris;
    params.walkableHeight = walker.height;
    params.walkableRadius = walker.radius;
    params.walkableClimb = walker.step_height;
    std::ranges::copy(polygons.bmin, params.bmin);
    std::ranges::copy(polygons.bmax, params.bmax);
    params.cs = grid.cell;
    params.ch = grid.cell_height;
    params.buildBvTree = true;
    unsigned char* data = nullptr;
    int size = 0;
    if (!dtCreateNavMeshData(&params, &data, &size)) {
        return fail("the navigation mesh does not fit in one tile: {} polygons with {} corners",
                    polygons.npolys, polygons.nverts);
    }
    impl.mesh.reset(dtAllocNavMesh());
    if (dtStatusFailed(impl.mesh->init(data, size, DT_TILE_FREE_DATA))) {
        dtFree(data);
        return fail("Detour refused the navigation mesh, of {} bytes", size);
    }
    impl.query.reset(dtAllocNavMeshQuery());
    if (dtStatusFailed(impl.query->init(impl.mesh.get(), kMostNodes))) {
        return fail("no memory to search the navigation mesh");
    }
    return built;
}

bool Mesh::fits(const World& world, const Walker& walker, std::span<const Gate> gates) const {
    if (impl_ == nullptr || impl_->walker != walker || impl_->gates.size() != gates.size()) {
        return false;
    }
    // std::ranges::equal here crashes the linker of MSVC 14.44 when it optimizes the whole program (ship).
    for (size_t i = 0; i < gates.size(); ++i) {
        if (impl_->gates[i] != gates[i]) {
            return false;
        }
    }
    return impl_->signature == physics::static_signature(world);
}

Reach Mesh::path(const Vec3& from, const Vec3& to, uint32_t closed, std::vector<Vec3>& corners) const {
    corners.clear();
    if (impl_ == nullptr || impl_->mesh == nullptr) {
        return Reach::Nowhere;
    }
    dtQueryFilter filter;
    unsigned short shut = 0;
    for (size_t i = 0; i < impl_->gates.size(); ++i) {
        if ((closed >> i & 1u) != 0) {
            shut = static_cast<unsigned short>(shut | gate_flag(i));
        }
    }
    filter.setExcludeFlags(shut);

    const dtNavMeshQuery& query = *impl_->query;
    dtPolyRef first = 0;
    dtPolyRef last = 0;
    Vec3 start(0.f);
    Vec3 end(0.f);
    query.findNearestPoly(&from.x, kReach.data(), &filter, &first, &start.x);
    query.findNearestPoly(&to.x, kReach.data(), &filter, &last, &end.x);
    if (first == 0 || last == 0) {
        return Reach::Nowhere;
    }
    std::array<dtPolyRef, kMostPolygons> polygons{};
    int count = 0;
    query.findPath(first, last, &start.x, &end.x, &filter, polygons.data(), &count, kMostPolygons);
    if (count == 0) {
        return Reach::Nowhere;
    }
    const dtPolyRef reached = polygons[static_cast<size_t>(count) - 1];
    if (reached != last) {
        const Vec3 wanted = end;
        query.closestPointOnPoly(reached, &wanted.x, &end.x, nullptr);
    }
    std::array<Vec3, kMostTurns> turns{};
    int turn_count = 0;
    query.findStraightPath(&start.x, &end.x, polygons.data(), count, &turns.front().x, nullptr, nullptr,
                           &turn_count, kMostTurns);
    for (int i = 1; i < turn_count; ++i) {
        corners.push_back(turns[static_cast<size_t>(i)]);
    }
    if (corners.empty()) {
        corners.push_back(end); // already there
    }
    return reached == last ? Reach::Whole : Reach::Partway;
}

void Mesh::edges(std::vector<Edge>& edges) const {
    const dtMeshTile* tile = impl_ != nullptr ? impl_->tile() : nullptr;
    if (tile == nullptr) {
        return;
    }
    for (int i = 0; i < tile->header->polyCount; ++i) {
        const dtPoly& polygon = tile->polys[i];
        const bool gate = polygon.flags != kOpenGround;
        for (size_t corner = 0; corner < polygon.vertCount; ++corner) {
            const size_t next = (corner + 1) % polygon.vertCount;
            const EdgeKind kind = polygon.neis[corner] == 0 ? EdgeKind::Border
                                  : gate                    ? EdgeKind::Gate
                                                            : EdgeKind::Inside;
            edges.push_back({.from = to_vec(&tile->verts[size_t{polygon.verts[corner]} * 3]),
                             .to = to_vec(&tile->verts[size_t{polygon.verts[next]} * 3]),
                             .kind = kind});
        }
    }
}

size_t Mesh::polygon_count() const {
    const dtMeshTile* tile = impl_ != nullptr ? impl_->tile() : nullptr;
    return tile != nullptr ? static_cast<size_t>(tile->header->polyCount) : 0;
}

} // namespace nr::nav
