#include "core/file.h"
#include "core/jobs.h"
#include "game/sim/bot.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "nav/nav.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <ostream> // doctest prints std::string_view with operator<<
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

struct Place {
    JobSystem jobs{2};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};
    World world{game::make_schema()};

    explicit Place(std::string_view scene, int ticks = 1) {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
        const Result<void> loaded = load_scene_text(world, scene, "test.json");
        REQUIRE_MESSAGE(loaded, (loaded ? "" : loaded.error().to_string()));
        for (int i = 0; i < ticks; ++i) {
            game::tick(world);
        }
    }

    nav::Mesh mesh(std::vector<nav::Gate> gates = {}) const {
        Result<nav::Mesh> built = nav::Mesh::build(world, {}, gates);
        REQUIRE_MESSAGE(built, (built ? "" : built.error().to_string()));
        return std::move(*built);
    }
};

std::string box(std::string_view name, Vec3 position, Vec3 half) {
    return std::format(R"("{}": {{"transform": {{"position": [{}, {}, {}]}},
        "collider": {{"half_extents": [{}, {}, {}]}}, "rigid_body": {{"motion": "static"}}}})",
                       name, position.x, position.y, position.z, half.x, half.y, half.z);
}

std::string scene(const std::vector<std::string>& entities) {
    std::string all;
    for (const std::string& entity : entities) {
        all += (all.empty() ? "" : ",\n") + entity;
    }
    return R"({"version": 1, "entities": {)" + all + "}}";
}

const std::string kFloor = box("floor", {0.f, -0.5f, 0.f}, {8.f, 0.5f, 8.f});

float length_of(Vec3 from, const std::vector<Vec3>& corners) {
    float length = 0.f;
    for (const Vec3& corner : corners) {
        length += glm::distance(from, corner);
        from = corner;
    }
    return length;
}

// How far the way passes from a box, seen from above.
float clearance(Vec3 from, const std::vector<Vec3>& corners, Vec3 center, Vec3 half) {
    float nearest = 1000.f;
    for (const Vec3& corner : corners) {
        for (int i = 0; i <= 100; ++i) {
            const Vec3 at = glm::mix(from, corner, static_cast<float>(i) / 100.f);
            const Vec3 out = glm::max(glm::abs(at - center) - half, Vec3(0.f));
            nearest = std::min(nearest, std::hypot(out.x, out.z));
        }
        from = corner;
    }
    return nearest;
}

} // namespace

TEST_CASE("nav: with nothing in the way, the way is straight") {
    const Place place(scene({kFloor}));
    std::vector<Vec3> corners;
    CHECK(place.mesh().path({-5, 0, -5}, {5, 0, 5}, 0, corners) == nav::Reach::Whole);
    REQUIRE(corners.size() == 1);
    CHECK(glm::distance(corners[0], Vec3(5, 0, 5)) < 0.1f);
}

TEST_CASE("nav: the way goes around the open end of a wall") {
    // From the edge of the floor to x = 2.
    const Vec3 center(-3.f, 1.f, 0.f);
    const Vec3 half(5.f, 1.f, 0.15f);
    const Place place(scene({kFloor, box("wall", center, half)}));
    const Vec3 from(-4.f, 0.f, -3.f);
    const Vec3 to(-4.f, 0.f, 3.f);
    std::vector<Vec3> corners;
    CHECK(place.mesh().path(from, to, 0, corners) == nav::Reach::Whole);
    CAPTURE(corners.size());
    CHECK(corners.size() >= 2);
    CHECK(clearance(from, corners, center, half) > 0.3f); // the walker's radius
    // The shortest that keeps the radius: to (2.3, +-0.45) and back.
    const float shortest = 2.f * std::hypot(6.3f, 2.55f) + 0.9f;
    CHECK(length_of(from, corners) > shortest - 0.1f);
    CHECK(length_of(from, corners) < shortest + 0.6f);
}

TEST_CASE("nav: steps and ramps are climbed, and what is too high is not") {
    std::vector<Vec3> corners;
    const auto platform = [](float height) {
        return box("platform", {4.f, height * 0.5f, 0.f}, {2.f, height * 0.5f, 2.f});
    };
    SUBCASE("a low step") {
        const Place place(scene({kFloor, platform(0.3f)}));
        CHECK(place.mesh().path({-4, 0, 0}, {4, 0.3f, 0}, 0, corners) == nav::Reach::Whole);
        CHECK(corners.back().y == doctest::Approx(0.3f).epsilon(0.2));
    }
    SUBCASE("a high one leads as near as it gets") {
        const Place place(scene({kFloor, platform(1.2f)}));
        CHECK(place.mesh().path({-4, 0, 0}, {4, 1.2f, 0}, 0, corners) == nav::Reach::Partway);
        CHECK(corners.back().x > 1.f);
        CHECK(corners.back().y < 0.2f);
    }
    SUBCASE("a high one with a ramp behind it") {
        // The ramp of the arena, from the east.
        const std::string ramp = R"("ramp": {"transform": {"position": [-0.0287, 0.5042, 0],
            "rotation": [0, 0, 0.145213, 0.9894]}, "collider": {"half_extents": [2.0881, 0.1, 1.5]},
            "rigid_body": {"motion": "static"}})";
        const Place place(scene({kFloor, platform(1.2f), ramp}));
        CHECK(place.mesh().path({4, 0, 5}, {4, 1.2f, 0}, 0, corners) == nav::Reach::Whole);
        CHECK(length_of({4, 0, 5}, corners) > 10.f); // around to the ramp and up
    }
}

TEST_CASE("nav: a closed gate is gone around, and an open one is gone through") {
    // Two walls with a doorway of 2 m at x = -5, and an open end at x = 4.
    const Place place(scene({kFloor, box("left", {-7.f, 1.f, 0.f}, {1.f, 1.f, 0.15f}),
                             box("right", {0.f, 1.f, 0.f}, {4.f, 1.f, 0.15f})}));
    const nav::Mesh mesh = place.mesh({{.center = {-5.f, 1.f, 0.f}, .half_extents = {1.f, 1.f, 0.15f}}});
    const Vec3 from(-5.f, 0.f, -3.f);
    const Vec3 to(-5.f, 0.f, 3.f);
    std::vector<Vec3> corners;
    CHECK(mesh.path(from, to, 0, corners) == nav::Reach::Whole);
    CHECK(length_of(from, corners) < 6.5f);
    CHECK(mesh.path(from, to, 1, corners) == nav::Reach::Whole);
    CHECK(length_of(from, corners) > 18.f);
    std::vector<nav::Edge> edges;
    mesh.edges(edges);
    CHECK(std::ranges::count(edges, nav::EdgeKind::Gate, &nav::Edge::kind) > 0);

    const std::vector<nav::Gate> many(nav::kMaxGates + 1);
    CHECK_FALSE(nav::Mesh::build(place.world, {}, many));
}

TEST_CASE("nav: the mesh is about the static bodies of now") {
    const std::string wall = box("wall", {0.f, 1.f, 0.f}, {3.f, 1.f, 0.15f});
    Place place(scene({kFloor, wall}), 0);
    std::vector<Vec3> corners;
    const nav::Mesh none = place.mesh();
    CHECK(none.polygon_count() == 0);
    CHECK(none.path({0, 0, -3}, {0, 0, 3}, 0, corners) == nav::Reach::Nowhere);
    CHECK(corners.empty());

    game::tick(place.world);
    CHECK_FALSE(none.fits(place.world, {}));
    const nav::Mesh mesh = place.mesh();
    CHECK(mesh.fits(place.world, {}));
    CHECK_FALSE(mesh.fits(place.world, {.radius = 0.5f}));
    CHECK(mesh.path({0, 0, -3}, {0, 0, 3}, 0, corners) == nav::Reach::Whole);
    CHECK(corners.size() > 1);
    std::vector<Vec3> outside;
    CHECK(mesh.path({0, 0, -3}, {0, 0, 300}, 0, outside) == nav::Reach::Nowhere);
    CHECK(outside.empty());

    // Another World with the same scene: the same mesh and the same way.
    const Place twin(scene({kFloor, wall}));
    CHECK(mesh.fits(twin.world, {}));
    std::vector<Vec3> same;
    twin.mesh().path({0, 0, -3}, {0, 0, 3}, 0, same);
    CHECK(same == corners);

    place.world.registry.destroy(place.world.find("wall"));
    game::tick(place.world);
    CHECK_FALSE(mesh.fits(place.world, {}));
    place.mesh().path({0, 0, -3}, {0, 0, 3}, 0, corners);
    CHECK(corners.size() == 1);
}

TEST_CASE("bots: get out of a dead end to reach the crown") {
    // The bot starts inside three walls that open away from the crown.
    const std::string crown =
        R"("crown": {"prefab": "prefabs/crown.json", "transform": {"position": [0, 0.3, -5]}})";
    const std::string start = R"("start": {"player_start": {"prefab": "prefabs/player.json"},
        "transform": {"position": [0, 0.95, 1]}})";
    Place place(scene({kFloor, box("back", {0.f, 1.5f, -2.f}, {3.f, 1.5f, 0.15f}),
                       box("left", {-3.f, 1.5f, 0.5f}, {0.15f, 1.5f, 2.5f}),
                       box("right", {3.f, 1.5f, 0.5f}, {0.15f, 1.5f, 2.5f}), crown, start}));
    game::Bots bots;
    std::vector<SlotCommand> commands(1);
    int ticks = 0;
    const auto taken = [&] {
        return place.world.registry.get<game::Crown>(place.world.find("crown")).holder != kNoEntity;
    };
    for (; ticks < 300 && !taken(); ++ticks) { // the way has 15 m, and a player runs 7 in a second
        commands[0] = {0, bots.command(place.world, 0, false)};
        game::tick(place.world, commands);
    }
    CAPTURE(ticks);
    CHECK(taken());
}

TEST_CASE("bots: what they do depends only on the World") {
    const Result<std::string> arena =
        read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/scenes/arena.json");
    REQUIRE(arena);
    Place place(*arena);
    game::Bots bots;
    std::vector<SlotCommand> commands(4);
    const auto play = [&](World& world, game::Bots& who, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            for (uint8_t slot = 0; slot < 4; ++slot) {
                commands[slot] = {slot, who.command(world, slot, slot == 0)};
            }
            game::tick(world, commands);
        }
        Snapshot now;
        world.save(now);
        return hash_snapshot(now);
    };
    play(place.world, bots, 900);
    Snapshot saved;
    place.world.save(saved);
    const uint64_t expected = play(place.world, bots, 600);

    Place later(*arena, 0);
    REQUIRE(later.world.restore(saved.bytes));
    game::Bots others;
    CHECK(play(later.world, others, 600) == expected);
}
