#include "assets/cooked.h"
#include "cook/cook.h"
#include "cook/gltf.h"
#include "cook/mesh.h"
#include "core/file.h"
#include "core/hash.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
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

using Triangle = std::array<assets::Vertex, 3>;

std::vector<Triangle> triangles_of(const assets::MeshData& mesh) {
    std::vector<Triangle> triangles;
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        triangles.push_back({mesh.vertices[mesh.indices[i]], mesh.vertices[mesh.indices[i + 1]],
                             mesh.vertices[mesh.indices[i + 2]]});
    }
    return triangles;
}

std::vector<Triangle> triangles_of(const assets::Mesh& mesh, const assets::Lod& lod) {
    std::vector<Triangle> triangles;
    for (size_t i = lod.first_index; i < lod.first_index + lod.index_count; i += 3) {
        triangles.push_back({assets::unpack(mesh, mesh.indices[i]), assets::unpack(mesh, mesh.indices[i + 1]),
                             assets::unpack(mesh, mesh.indices[i + 2])});
    }
    return triangles;
}

// Half of a step, in each axis, is what packing may move a point.
float step_of(const assets::Mesh& mesh) {
    return mesh.cube.size / 65535.f;
}

bool same(const assets::Vertex& a, const assets::Vertex& b, float step) {
    return glm::distance(a.position, b.position) <= step && glm::distance(a.normal, b.normal) < 0.001f &&
           std::abs(a.u - b.u) < 0.0001f && std::abs(a.v - b.v) < 0.0001f;
}

// In any order, and starting at any corner, but facing the same way.
bool same(const std::vector<Triangle>& a, const std::vector<Triangle>& b, float step) {
    return a.size() == b.size() && std::ranges::all_of(a, [&](const Triangle& x) {
               return std::ranges::any_of(b, [&](const Triangle& y) {
                   constexpr std::array<std::array<size_t, 3>, 3> kTurns{{{0, 1, 2}, {1, 2, 0}, {2, 0, 1}}};
                   return std::ranges::any_of(kTurns, [&](const std::array<size_t, 3>& turn) {
                       return same(x[0], y[turn[0]], step) && same(x[1], y[turn[1]], step) &&
                              same(x[2], y[turn[2]], step);
                   });
               });
           });
}

bool same(const cook::ImportedModel& a, const assets::Model& b) {
    if (a.parts.size() != b.parts.size() || a.materials.size() != b.materials.size()) {
        return false;
    }
    for (size_t i = 0; i < a.parts.size(); ++i) {
        const assets::Mesh& mesh = b.parts[i].mesh;
        if (a.parts[i].material != b.parts[i].material ||
            !same(triangles_of(a.parts[i].mesh), triangles_of(mesh, mesh.lods[0]), step_of(mesh))) {
            return false;
        }
    }
    for (size_t i = 0; i < a.materials.size(); ++i) {
        if (a.materials[i].name != b.materials[i].name ||
            a.materials[i].base_color != b.materials[i].base_color ||
            a.materials[i].color_texture != b.materials[i].color_texture) {
            return false;
        }
    }
    return true;
}

// From a point to the nearest one of a triangle.
float distance_to(const Vec3& p, const Triangle& t) {
    const Vec3 a = t[0].position;
    const Vec3 b = t[1].position;
    const Vec3 c = t[2].position;
    const Vec3 normal = glm::cross(b - a, c - a);
    const auto along = [&](const Vec3& from, const Vec3& to) {
        const Vec3 edge = to - from;
        const float length = glm::dot(edge, edge);
        const float at = length > 0.f ? std::clamp(glm::dot(p - from, edge) / length, 0.f, 1.f) : 0.f;
        return glm::distance(p, from + edge * at);
    };
    const auto inside = [&](const Vec3& from, const Vec3& to) {
        return glm::dot(glm::cross(to - from, p - from), normal) >= 0.f;
    };
    if (glm::length(normal) > 0.f && inside(a, b) && inside(b, c) && inside(c, a)) {
        return std::abs(glm::dot(p - a, glm::normalize(normal)));
    }
    return std::min({along(a, b), along(b, c), along(c, a)});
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

TEST_CASE("cook: a detailed mesh gets simpler versions that stay near the surface") {
    const Result<cook::ImportedModel> source = cook::read_gltf(kModels / "knot.glb");
    REQUIRE(source);
    const assets::MeshData& original = source->parts[0].mesh;
    const assets::Mesh mesh = cook::make_mesh(original, assets::cube_around(original));
    REQUIRE(mesh.lods.size() >= 4);
    CHECK(mesh.lods[0].index_count == original.indices.size());
    CHECK(mesh.lods[0].error == 0.f);
    for (size_t i = 1; i < mesh.lods.size(); ++i) {
        CAPTURE(i);
        const assets::Lod& lod = mesh.lods[i];
        CHECK(lod.index_count * 10 <= mesh.lods[i - 1].index_count * 8);
        CHECK(lod.error >= mesh.lods[i - 1].error);
        const std::vector<Triangle> triangles = triangles_of(mesh, lod);
        float worst = 0.f;
        for (size_t v = 0; v < original.vertices.size(); v += 41) {
            float nearest = 1.f;
            for (const Triangle& triangle : triangles) {
                nearest = std::min(nearest, distance_to(original.vertices[v].position, triangle));
            }
            worst = std::max(worst, nearest);
        }
        CAPTURE(lod.error);
        // The library's error is an average around each point, so the worst one is a bit larger.
        CHECK(worst <= lod.error * 2.f + step_of(mesh));
    }
}

TEST_CASE("cook: parts that touch keep touching") {
    // Two quads side by side, of different sizes: alone, each would be packed with other steps.
    const auto quad = [](float left, float right) {
        const Vec3 up{0.f, 0.f, 1.f};
        return assets::MeshData{.vertices = {{.position = {left, 0.f, 0.f}, .normal = up},
                                             {.position = {right, 0.f, 0.f}, .normal = up},
                                             {.position = {right, 0.7f, 0.f}, .normal = up},
                                             {.position = {left, 0.7f, 0.f}, .normal = up}},
                                .indices = {0, 1, 2, 0, 2, 3}};
    };
    const assets::MeshData a = quad(-3.1f, 0.123f);
    const assets::MeshData b = quad(0.123f, 0.3f);
    const assets::Cube cube = assets::cube_around(assets::cube_around(a), assets::cube_around(b));
    const assets::Mesh left = cook::make_mesh(a, cube);
    const assets::Mesh right = cook::make_mesh(b, cube);
    const auto touching = [](const assets::Mesh& mesh, float x) {
        std::vector<std::array<uint16_t, 3>> points;
        for (uint32_t i = 0; i < mesh.vertices.size(); ++i) {
            if (std::abs(assets::unpack(mesh, i).position.x - x) < 0.001f) {
                points.push_back(mesh.vertices[i].position);
            }
        }
        std::ranges::sort(points);
        return points;
    };
    CHECK(touching(left, 0.123f).size() == 2);
    CHECK(touching(left, 0.123f) == touching(right, 0.123f));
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
    CHECK(flag->parts[0].mesh.cube.size == 2.f);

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
    CHECK(hash_bytes(assets::write_cooked(*model, {})) == 12021908689392297353u);
}
#endif
