#include "render/renderer.h"
#include "render/shadows.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <ostream>
#include <set>
#include <vector>

using namespace nr;
using namespace nr::render;

namespace {

constexpr platform::Extent kSize{.width = 200, .height = 200};

Instance place(MeshId mesh, const Vec3& position, const Vec3& scale = Vec3(1.f)) {
    return {.transform = glm::scale(glm::translate(Mat4(1.f), position), scale), .mesh = mesh};
}

Light spot(const Vec3& position, float range) {
    return {.position = position, .range = range, .cos_inner = 0.9f, .cos_outer = 0.85f, .shadow = true};
}

size_t redrawn(const ShadowCache& cache) {
    return static_cast<size_t>(std::ranges::count_if(cache.tiles(), &ShadowTile::redraw));
}

assets::Picture must(const Result<assets::Picture>& picture) {
    REQUIRE_MESSAGE(picture, (picture ? "" : picture.error().to_string()));
    return *picture;
}

} // namespace

TEST_CASE("shadows: a tile is drawn again only when something moves where its light reaches") {
    ShadowCache cache;
    Frame frame;
    frame.lights = {spot({0.f, 4.f, 0.f}, 5.f),
                    Light{.position = {20.f, 2.f, 0.f}, .range = 5.f, .shadow = true},
                    Light{.position = {0.f, 2.f, 0.f}, .range = 5.f}};
    std::vector<assets::Sphere> bounds;
    const auto move = [&](const Vec3& near_spot, const Vec3& near_lamp, const Vec3& nowhere) {
        frame.instances.clear();
        bounds.clear();
        for (const Vec3& at : {near_spot, near_lamp, nowhere}) {
            frame.instances.push_back(place({0}, at));
            bounds.push_back({.center = at, .radius = 1.f});
        }
        REQUIRE(cache.plan(frame, bounds, 0));
        return redrawn(cache);
    };
    const Vec3 a(0.f);
    const Vec3 b(20.f, 0.f, 0.f);
    const Vec3 c(50.f, 0.f, 0.f);
    CHECK(move(a, b, c) == 7); // one of the spot, six of the lamp, none of the light without a shadow
    CHECK(cache.of_lights()[0].count == 1);
    CHECK(cache.of_lights()[1].count == 6);
    CHECK(cache.of_lights()[2].count == 0);
    std::set<uint32_t> places;
    for (const ShadowTile& tile : cache.tiles()) {
        places.insert(tile.place);
    }
    CHECK(places.size() == 7);

    CHECK(move(a, b, c) == 0);
    CHECK(move(a, b, c + Vec3(1.f)) == 0);
    CHECK(move(a + Vec3(0.01f), b, c) == 1);
    CHECK(move(a + Vec3(0.01f), b + Vec3(0.01f), c) == 6);

    // The order of the lights says nothing about which tiles they have.
    std::swap(frame.lights[0], frame.lights[1]);
    CHECK(move(a + Vec3(0.01f), b + Vec3(0.01f), c) == 0);
    CHECK(cache.of_lights()[0].count == 6);
    frame.lights.erase(frame.lights.begin());
    CHECK(move(a + Vec3(0.01f), b + Vec3(0.01f), c) == 0);
    CHECK(cache.tiles().size() == 1);

    // Another color is the same shadow; another place is not. Neither is another shape under the same id.
    frame.lights[0].color = Vec3(2.f);
    CHECK(move(a + Vec3(0.01f), b, c) == 0);
    frame.lights[0].position.x += 0.1f;
    CHECK(move(a + Vec3(0.01f), b, c) == 1);
    REQUIRE(cache.plan(frame, bounds, 1));
    CHECK(redrawn(cache) == 1);
}

TEST_CASE("shadows: more than the atlas holds is an error that says so") {
    ShadowCache cache;
    Frame frame;
    for (uint32_t i = 0; i < kShadowTiles; ++i) {
        frame.lights.push_back(spot({static_cast<float>(i) * 10.f, 4.f, 0.f}, 5.f));
    }
    REQUIRE(cache.plan(frame, {}, 0));
    CHECK(redrawn(cache) == kShadowTiles);
    // Every light moves, and the new tiles fit where the old ones were.
    for (Light& light : frame.lights) {
        light.position.z += 1.f;
    }
    REQUIRE(cache.plan(frame, {}, 0));
    CHECK(redrawn(cache) == kShadowTiles);
    frame.lights.push_back(spot({0.f, 4.f, 50.f}, 5.f));
    const Result<void> full = cache.plan(frame, {}, 0);
    REQUIRE_FALSE(full);
    CHECK(full.error().to_string().find("need 65 tiles, and there are 64") != std::string::npos);
}

TEST_CASE("shadows: nothing is lit behind a box, and a surface does not shade itself") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Result<MeshId> box = renderer->add_mesh("box", assets::pack(assets::make_box(Vec3(0.5f))));
    REQUIRE(box);
    // The floor seen from straight above, 10 m wide: a pixel is 5 cm.
    Frame frame{.sun = {.color = Vec3(0.f), .ambient = Vec3(0.05f)}};
    frame.instances = {place(*box, {0.f, -0.5f, 0.f}, {30.f, 1.f, 30.f})};
    frame.views = {{.camera = look_from({0.f, 8.6602540f, 0.f}, Vec3(0.f))}};

    for (const bool cone : {true, false}) {
        CAPTURE(cone);
        // Low on the left, so the light grazes the floor on the right.
        Light light{.position = {-4.f, 1.5f, 0.f}, .range = 14.f, .color = Vec3(80.f)};
        if (cone) {
            light.direction = glm::normalize(Vec3(1.f, -0.35f, 0.f));
            light.cos_outer = 0.75f;
            light.cos_inner = 0.8f;
        }
        frame.instances.resize(1);
        frame.lights = {light};
        const assets::Picture open = must(renderer->capture(frame, kSize));
        frame.lights[0].shadow = true;
        const assets::Picture alone = must(renderer->capture(frame, kSize));
        CHECK(renderer->shadow_tiles_drawn() == (cone ? 1 : 6));
        int worst = 0;
        for (size_t i = 0; i < open.rgba.size(); ++i) {
            worst = std::max(worst, std::abs(int{open.rgba[i]} - int{alone.rgba[i]}));
        }
        CHECK(worst <= 1);
        static_cast<void>(must(renderer->capture(frame, kSize)));
        CHECK(renderer->shadow_tiles_drawn() == 0); // nothing moved

        // A box of 1 m in the middle hides a strip to its right.
        frame.instances.push_back(place(*box, {0.f, 0.5f, 0.f}));
        const assets::Picture hidden = must(renderer->capture(frame, kSize));
        CHECK(renderer->shadow_tiles_drawn() == (cone ? 1 : 6));
        frame.lights.clear();
        const assets::Picture dark = must(renderer->capture(frame, kSize));
        const auto color = [](const assets::Picture& picture, float x, float z) {
            return int{picture.at(static_cast<uint32_t>(100.f + x * 20.f),
                                  static_cast<uint32_t>(100.f + z * 20.f))[0]};
        };
        // From the light over the top of the box, 1 m high and 4.5 m away: the shadow ends at x = 9.5.
        for (const float x : {0.7f, 1.5f, 3.f, 4.5f}) {
            CAPTURE(x);
            CHECK(color(hidden, x, 0.f) == color(dark, x, 0.f));
            CHECK(color(open, x, 0.f) > color(dark, x, 0.f) + 10);
            // The edges go from the light past the corners of the near side, 3.5 m away.
            const float edge = 0.5f * (x + 4.f) / 3.5f;
            CHECK(color(hidden, x, edge - 0.15f) == color(dark, x, 0.f));
            if (edge + 0.15f < 4.f) {
                CHECK(std::abs(color(hidden, x, edge + 0.15f) - color(open, x, edge + 0.15f)) <= 1);
            }
        }
        CHECK(std::abs(color(hidden, -2.f, 0.f) - color(open, -2.f, 0.f)) <= 1);

        // What does not stop the light, such as the lamp itself.
        frame.lights = {light};
        frame.lights[0].shadow = true;
        frame.instances[1].shadow = false;
        const assets::Picture through = must(renderer->capture(frame, kSize));
        CHECK(std::abs(color(through, 1.5f, 0.f) - color(open, 1.5f, 0.f)) <= 1);
    }
}
