// What is reloaded during the game must look as if it had been loaded that way, and not take more memory each
// time.

#include "assets/cooked.h"
#include "assets/mesh.h"
#include "cook/cook.h"
#include "core/file.h"
#include "game/present/extract.h"
#include "game/sim/schema.h"
#include "render/shaders.h"
#include "sim/scene.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <array>
#include <optional>
#include <ostream>

namespace nr::render::shaders {
std::span<const uint32_t> furnace(); // tests/render/furnace.slang
}

using namespace nr;
using render::Renderer;

namespace {

constexpr std::string_view kScene = R"({"version": 1, "entities": {
    "ball": {"transform": {"position": [-1, 0, 0]}, "visual": {"shape": "sphere", "material": "materials/a.json"}},
    "thing": {"transform": {"position": [1, 0, 0]}, "visual": {"model": "models/thing.glb"}}}})";
constexpr platform::Extent kSize{.width = 160, .height = 90};

struct Fixture {
    TempDir dir;
    std::filesystem::path sources = std::filesystem::path(NEAR_SOURCE_DIR) / "assets";
    World world{game::make_schema()};

    Fixture() {
        for (const char* folder : {"config", "materials", "models", "textures"}) {
            std::filesystem::create_directories(dir / "assets" / folder);
        }
        copy("config/quality.json", "config/quality.json");
        REQUIRE(write_text_atomic(dir / "assets" / "config/effects.json", R"({"version": 1})"));
        copy("models/crown.glb", "models/thing.glb");
        copy("textures/tiles.png", "textures/a.png");
        material(R"({"version": 1, "color_texture": "textures/a.png"})");
        cook();
        REQUIRE(load_scene_text(world, kScene, "t.json"));
    }

    void copy(const char* from, const char* to) const {
        std::filesystem::copy_file(sources / from, dir / "assets" / to,
                                   std::filesystem::copy_options::overwrite_existing);
    }

    void material(std::string_view text) const {
        REQUIRE(write_text_atomic(dir / "assets" / "materials/a.json", text));
    }

    void cook() const {
        const Result<cook::Report> report = cook::cook(dir / "assets", dir / "cooked");
        REQUIRE(report);
        REQUIRE(report->errors.empty());
    }

    game::Extractor extractor(Renderer& renderer) const {
        return {game::loader_for(renderer), {.assets = dir / "assets", .cooked = dir / "cooked"}};
    }

    assets::Picture picture(Renderer& renderer, game::Extractor& extractor) const {
        REQUIRE(extractor.capture(world));
        render::Frame frame;
        extractor.extract(1.f, frame);
        frame.views = {{.camera = render::look_from({0.f, 0.5f, 3.f}, Vec3(0.f))}};
        Result<assets::Picture> picture = renderer.capture(frame, kSize);
        REQUIRE(picture);
        return std::move(*picture);
    }
};

} // namespace

TEST_CASE("reload: a texture, a material and a model change what is drawn, and mistakes do not") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Fixture f;
    game::Extractor extractor = f.extractor(*renderer);
    assets::Picture before = f.picture(*renderer, extractor);
    // The same as in a game opened now, and not as before.
    const auto changed = [&](const char* path) {
        const Result<bool> reloaded = extractor.reload(path);
        REQUIRE_MESSAGE(reloaded, (reloaded ? "" : reloaded.error().to_string()));
        CHECK(*reloaded);
        const assets::Picture now = f.picture(*renderer, extractor);
        CHECK_FALSE(assets::compare(now, before).same);
        std::optional<Renderer> other = gpu::renderer_or_skip();
        REQUIRE(other);
        game::Extractor fresh = f.extractor(*other);
        CHECK(now.rgba == f.picture(*other, fresh).rgba);
        before = now;
    };
    f.copy("textures/tiles_surface.png", "textures/a.png");
    f.cook();
    changed("textures/a.png");
    f.material(R"({"version": 1, "color": [1, 0.2, 0.1], "metallic": 1, "roughness": 0.3})");
    changed("materials/a.json");
    f.copy("models/crate.glb", "models/thing.glb");
    f.cook();
    changed("models/thing.glb");

    f.material(R"({"version": 1, "metalic": 1})");
    const Result<bool> wrong = extractor.reload("materials/a.json");
    REQUIRE_FALSE(wrong);
    CHECK(wrong.error().to_string().find("metallic") != std::string::npos);
    REQUIRE(write_text_atomic(f.dir / "cooked" / "models/thing.glb.cooked", "damaged"));
    CHECK_FALSE(extractor.reload("models/thing.glb"));
    CHECK(f.picture(*renderer, extractor).rgba == before.rgba);

    const Result<bool> unknown = extractor.reload("textures/other.png");
    REQUIRE(unknown);
    CHECK_FALSE(*unknown);
}

TEST_CASE("reload: a model reloaded many times takes the place of the one before") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Fixture f;
    f.copy("models/knot.glb", "models/thing.glb");
    f.cook();
    game::Extractor extractor = f.extractor(*renderer);
    const assets::Picture first = f.picture(*renderer, extractor);
    // Until here only the first of the two frames in flight has memory for its data.
    REQUIRE(extractor.reload("models/thing.glb"));
    CHECK(f.picture(*renderer, extractor).rgba == first.rgba);
    const uint64_t memory = renderer->gpu_memory_bytes();
    // More times than the engine has room for its vertices.
    const Result<assets::Model> knot = assets::load_model(f.dir / "cooked", "models/thing.glb");
    REQUIRE(knot);
    const size_t times = 1'000'000 / knot->parts.at(0).mesh.vertices.size() + 2;
    for (size_t i = 0; i < times; ++i) {
        REQUIRE(extractor.reload("models/thing.glb"));
    }
    CHECK(f.picture(*renderer, extractor).rgba == first.rgba);
    CHECK(renderer->gpu_memory_bytes() == memory);
}

TEST_CASE("reload: a shader takes the place of the one in use, unless it is not one") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Fixture f;
    game::Extractor extractor = f.extractor(*renderer);
    const assets::Picture before = f.picture(*renderer, extractor);
    REQUIRE(renderer->replace_shader("scene", render::shaders::scene()));
    REQUIRE(renderer->replace_shader("lines", render::shaders::lines()));
    REQUIRE(renderer->replace_shader("ui", render::shaders::ui()));
    CHECK(f.picture(*renderer, extractor).rgba == before.rgba);
    // Another one that also fills the screen from three vertices, without tone mapping.
    REQUIRE(renderer->replace_shader("tonemap", render::shaders::furnace()));
    CHECK(f.picture(*renderer, extractor).rgba != before.rgba);

    CHECK_FALSE(renderer->replace_shader("scene", std::array<uint32_t, 8>{1, 2, 3}));
    const Result<void> unknown = renderer->replace_shader("mesh", render::shaders::scene());
    REQUIRE_FALSE(unknown);
    CHECK(unknown.error().to_string().find("mesh") != std::string::npos);
}

TEST_CASE("reload: the quality of the picture") {
    const Fixture f;
    const std::filesystem::path file = f.dir / "assets" / "config" / "quality.json";
    game::Extractor extractor({}, {.assets = f.dir / "assets", .cooked = f.dir / "cooked"});
    REQUIRE(write_text_atomic(file, R"({"version": 1, "one_view": {"samples": 8}})"));
    CHECK(extractor.reload(std::string(assets::kQualityPath)).value_or(false));
    CHECK(extractor.quality(1).samples == 8);
    CHECK(extractor.quality(3).samples == 2);
    REQUIRE(write_text_atomic(file, R"({"version": 1, "one_view": {"samples": 3}})"));
    const Result<bool> wrong = extractor.reload(std::string(assets::kQualityPath));
    REQUIRE_FALSE(wrong);
    CHECK(wrong.error().to_string().find("samples is 1, 2, 4 or 8, got 3") != std::string::npos);
    CHECK(extractor.quality(1).samples == 8);
}
