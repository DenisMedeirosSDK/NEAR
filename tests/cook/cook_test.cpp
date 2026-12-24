#include "assets/cooked.h"
#include "cook/cook.h"
#include "cook/gltf.h"
#include "core/file.h"
#include "core/hash.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <cstring>
#include <ostream>
#include <span>
#include <string>
#include <vector>

using namespace nr;
using Names = std::vector<std::string>;

namespace {

const std::filesystem::path kModels = std::filesystem::path(NEAR_SOURCE_DIR) / "assets/models";

// A triangle whose points are in a file next to it.
constexpr std::string_view kFlag = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
    "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
    "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[9,9,0]}],
    "bufferViews":[{"buffer":0,"byteLength":36}],"buffers":[{"byteLength":36,"uri":"flag%20points.bin"}]})";

struct Kitchen {
    TempDir temp;
    std::filesystem::path assets = temp / "assets";
    std::filesystem::path output = temp / "cooked";

    Kitchen() {
        copy("axes.glb");
        copy("crate.glb");
        REQUIRE(write_text_atomic(assets / "models/flag.gltf", kFlag));
        points(1.f);
    }

    void copy(const char* model) const {
        std::filesystem::create_directories(assets / "models");
        std::filesystem::copy_file(kModels / model, assets / "models" / model);
    }

    void points(float x) const {
        const float corners[9] = {0.f, 0.f, 0.f, x, 0.f, 0.f, 0.f, 1.f, 0.f};
        REQUIRE(write_atomic(assets / "models/flag points.bin", std::as_bytes(std::span(corners))));
    }

    cook::Report run(bool force = false) const {
        Result<cook::Report> report = cook::cook(assets, output, force);
        REQUIRE(report);
        return std::move(*report);
    }
};

bool same(const assets::Model& a, const assets::Model& b) {
    if (a.parts.size() != b.parts.size() || a.materials.size() != b.materials.size()) {
        return false;
    }
    for (size_t i = 0; i < a.parts.size(); ++i) {
        const auto& x = a.parts[i].mesh.vertices;
        const auto& y = b.parts[i].mesh.vertices;
        if (a.parts[i].material != b.parts[i].material ||
            a.parts[i].mesh.indices != b.parts[i].mesh.indices || x.size() != y.size() ||
            std::memcmp(x.data(), y.data(), x.size() * sizeof(assets::Vertex)) != 0) {
            return false;
        }
    }
    for (size_t i = 0; i < a.materials.size(); ++i) {
        if (a.materials[i].name != b.materials[i].name ||
            a.materials[i].base_color != b.materials[i].base_color ||
            a.materials[i].texture != b.materials[i].texture) {
            return false;
        }
    }
    return true;
}

std::string error_of(const Result<assets::Model>& model) {
    return model ? std::string("no error") : model.error().to_string();
}

} // namespace

TEST_CASE("cook: the cooked model is the one in the source") {
    const Kitchen kitchen;
    kitchen.run();
    for (const char* name : {"models/axes.glb", "models/crate.glb", "models/flag.gltf"}) {
        CAPTURE(name);
        const Result<cook::ImportedModel> source = cook::read_gltf(kitchen.assets / name);
        const Result<assets::Model> cooked = assets::load_model(kitchen.output, name);
        REQUIRE(source);
        REQUIRE_MESSAGE(cooked, error_of(cooked));
        CHECK(same(*source, *cooked));
        CHECK(cooked->textures.size() == source->pictures.size());
    }
}

TEST_CASE("cook: only what changed is cooked again") {
    const Kitchen kitchen;
    CHECK(kitchen.run().cooked == Names{"models/axes.glb", "models/crate.glb", "models/flag.gltf"});
    const cook::Report again = kitchen.run();
    CHECK(again.cooked.empty());
    CHECK(again.current == 3);
    CHECK(kitchen.run(true).cooked.size() == 3);

    kitchen.points(2.f); // a file that the model uses, and not the model
    CHECK(kitchen.run().cooked == Names{"models/flag.gltf"});
    const Result<assets::Model> flag = assets::load_model(kitchen.output, "models/flag.gltf");
    REQUIRE(flag);
    CHECK(flag->parts[0].mesh.vertices[1].position.x == 2.f);

    std::filesystem::remove(kitchen.assets / "models/axes.glb");
    const cook::Report without = kitchen.run();
    CHECK(without.removed == Names{"models/axes.glb"});
    CHECK_FALSE(std::filesystem::exists(assets::cooked_path(kitchen.output, "models/axes.glb")));
}

TEST_CASE("cook: a damaged file is reported by the game and made again by the kitchen") {
    const Kitchen kitchen;
    kitchen.run();
    const std::filesystem::path path = assets::cooked_path(kitchen.output, "models/crate.glb");
    const Result<std::vector<std::byte>> good = read_bytes(path);
    REQUIRE(good);
    for (const size_t at : {size_t{0}, size_t{5}, size_t{30}, good->size() - 1}) {
        CAPTURE(at);
        std::vector<std::byte> bad = *good;
        bad[at] ^= std::byte{1};
        REQUIRE(write_atomic(path, bad));
        const std::string error = error_of(assets::load_model(kitchen.output, "models/crate.glb"));
        CHECK(error.contains("models/crate.glb"));
        CHECK(error.contains("near.py cook"));
        CHECK(kitchen.run().cooked == Names{"models/crate.glb"});
    }
    REQUIRE(write_atomic(path, std::span(*good).first(good->size() / 2)));
    CHECK(error_of(assets::load_model(kitchen.output, "models/crate.glb")).contains("damaged"));
    CHECK(error_of(assets::load_model(kitchen.output, "models/none.glb")).contains("does not exist"));
}

TEST_CASE("cook: one bad source does not stop the others, and keeps what was cooked before") {
    const Kitchen kitchen;
    kitchen.run();
    REQUIRE(write_text_atomic(kitchen.assets / "models/crate.glb", "not a model"));
    std::filesystem::remove(kitchen.assets / "models/flag points.bin");
    std::filesystem::remove_all(kitchen.output / "models/axes.glb.cooked");
    const cook::Report report = kitchen.run();
    CHECK(report.cooked == Names{"models/axes.glb"});
    REQUIRE(report.errors.size() == 2);
    CHECK(report.errors[0].to_string().contains("crate.glb"));
    CHECK(report.errors[1].to_string().contains("flag.gltf"));
    CHECK(report.errors[1].to_string().contains("flag points.bin' does not exist"));
    CHECK(assets::load_model(kitchen.output, "models/crate.glb"));
    CHECK_FALSE(cook::cook(kitchen.temp / "nothing", kitchen.output));
}

#if defined(_MSC_VER) && !defined(__clang__)
// One compiler is enough: the encoder may round differently in another one.
TEST_CASE("cook: a change in what is cooked comes with a new version") {
    // When this fails, the same source gives another result. If that is on purpose, change kCookVersion in
    // engine/cook/cook.cpp, or kCookedFormat when the layout changed, so that nobody keeps the old files;
    // then write the new hash here.
    const Kitchen kitchen;
    kitchen.run();
    const Result<assets::Model> model = assets::load_model(kitchen.output, "models/crate.glb");
    REQUIRE(model);
    CHECK(hash_bytes(assets::write_cooked(*model, {})) == 17615067397303806434u);
}
#endif
