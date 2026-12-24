#include "cook/gltf.h"
#include "core/file.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <format>
#include <ostream>
#include <string>
#include <string_view>

using namespace nr;
using namespace nr::assets;
using nr::cook::read_gltf;

namespace {

const std::filesystem::path kModels = std::filesystem::path(NEAR_SOURCE_DIR) / "assets/models";

struct Bounds {
    Vec3 low{1e9f};
    Vec3 high{-1e9f};
};

Bounds bounds_of(const MeshData& mesh) {
    Bounds bounds;
    for (const Vertex& vertex : mesh.vertices) {
        bounds.low = glm::min(bounds.low, vertex.position);
        bounds.high = glm::max(bounds.high, vertex.position);
    }
    return bounds;
}

// Normals have length 1 and agree with the side the triangles face.
bool faces_out(const MeshData& mesh) {
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        const Vertex& a = mesh.vertices[mesh.indices[i]];
        const Vertex& b = mesh.vertices[mesh.indices[i + 1]];
        const Vertex& c = mesh.vertices[mesh.indices[i + 2]];
        const Vec3 side = glm::normalize(glm::cross(b.position - a.position, c.position - a.position));
        if (glm::dot(side, a.normal) < 0.999f) {
            return false;
        }
    }
    return true;
}

// One triangle, (0,0,0) (1,0,0) (0,1,0), without normals or indices. The rest of the file is the test's.
std::string triangle_file(std::string_view nodes,
                          std::string_view primitive = R"("attributes":{"POSITION":0})",
                          std::string_view more = "", int count = 3) {
    return std::format(R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0]}}],"nodes":[{}],
        "meshes":[{{"name":"flag","primitives":[{{{}}}]}}],
        "accessors":[{{"bufferView":0,"componentType":5126,"count":{},"type":"VEC3","min":[0,0,0],"max":[1,1,0]}}],
        "bufferViews":[{{"buffer":0,"byteLength":36}}],
        "buffers":[{{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}}]{}}})",
                       nodes, primitive, count, more);
}

Result<cook::ImportedModel> read(const TempDir& dir, std::string_view text) {
    REQUIRE(write_text_atomic(dir / "test.gltf", text));
    return read_gltf(dir / "test.gltf");
}

std::string error_of(const Result<cook::ImportedModel>& model) {
    return model ? std::string("no error") : model.error().to_string();
}

} // namespace

TEST_CASE("gltf: the axes model has the right orientation and scale") {
    const Result<cook::ImportedModel> model = read_gltf(kModels / "axes.glb");
    REQUIRE_MESSAGE(model, error_of(model));
    REQUIRE(model->parts.size() == 4);
    const auto part = [&](std::string_view name) -> const MeshData& {
        return std::ranges::find_if(
                   model->parts,
                   [&](const cook::ImportedPart& p) { return model->materials[p.material].name == name; })
            ->mesh;
    };
    CHECK(bounds_of(part("x")).high.x == doctest::Approx(1.f));
    CHECK(bounds_of(part("y")).high.y == doctest::Approx(2.f));
    CHECK(bounds_of(part("z")).high.z == doctest::Approx(3.f));
    CHECK(bounds_of(part("front")).low.z == doctest::Approx(-0.5f));
    CHECK(model->materials[model->parts[0].material].base_color.x == doctest::Approx(0.8f));
    CHECK(std::ranges::all_of(model->parts, [](const cook::ImportedPart& p) { return faces_out(p.mesh); }));
}

TEST_CASE("gltf: the crate brings its picture, upright on the sides") {
    const Result<cook::ImportedModel> model = read_gltf(kModels / "crate.glb");
    REQUIRE_MESSAGE(model, error_of(model));
    REQUIRE(model->parts.size() == 1);
    REQUIRE(model->pictures.size() == 1);
    CHECK(model->materials.at(0).color_texture == 0);
    CHECK(model->pictures[0].picture.width == 128);
    const MeshData& mesh = model->parts[0].mesh;
    CHECK(faces_out(mesh));
    CHECK(bounds_of(mesh).low == Vec3(-0.5f));
    CHECK(bounds_of(mesh).high == Vec3(0.5f));
    for (const Vertex& vertex : mesh.vertices) {
        if (vertex.normal.y == 0.f) {
            CHECK(vertex.v == (vertex.position.y > 0.f ? 0.f : 1.f)); // row 0 of the picture is the top
        }
    }
}

TEST_CASE("gltf: nodes place the mesh, and a mirrored one still faces out") {
    const TempDir dir;
    // The child is 2 m up, and the parent turns it 90 degrees around +Z: up becomes -X.
    const Result<cook::ImportedModel> turned = read(
        dir,
        triangle_file(
            R"({"children":[1],"rotation":[0,0,0.70710678,0.70710678]},{"mesh":0,"translation":[0,2,0]})"));
    REQUIRE_MESSAGE(turned, error_of(turned));
    REQUIRE(turned->parts.size() == 1);
    CHECK(turned->parts[0].material == kNone);
    CHECK(turned->parts[0].mesh.vertices.at(0).position.x == doctest::Approx(-2.f));
    CHECK(turned->parts[0].mesh.vertices.at(1).position.y == doctest::Approx(1.f));
    CHECK(turned->parts[0].mesh.vertices.at(0).normal.z ==
          doctest::Approx(1.f)); // made here: the file has none
    CHECK(faces_out(turned->parts[0].mesh));

    const Result<cook::ImportedModel> mirrored = read(dir, triangle_file(R"({"mesh":0,"scale":[-1,1,1]})"));
    REQUIRE_MESSAGE(mirrored, error_of(mirrored));
    CHECK(bounds_of(mirrored->parts[0].mesh).low.x == -1.f);
    CHECK(mirrored->parts[0].mesh.vertices.at(0).normal.z == doctest::Approx(1.f));
    CHECK(faces_out(mirrored->parts[0].mesh));
}

TEST_CASE("gltf: errors say what is wrong and where") {
    const TempDir dir;
    const auto error = [&](std::string_view text) { return error_of(read(dir, text)); };
    CHECK(error("not json").find("test.gltf") != std::string::npos);
    CHECK(error("version https://git-lfs.github.com/spec/v1").find("git lfs pull") != std::string::npos);

    const std::string lines =
        error(triangle_file(R"({"mesh":0})", R"("attributes":{"POSITION":0},"mode":1)"));
    CHECK(lines.find("only triangle lists") != std::string::npos);
    CHECK(lines.find("in mesh 'flag'") != std::string::npos);
    CHECK(error(triangle_file("{}")).find("no mesh") != std::string::npos);
    // More vertices than the buffer has.
    CHECK(error(triangle_file(R"({"mesh":0})", R"("attributes":{"POSITION":0})", "", 6)) != "no error");
    CHECK(error(triangle_file(R"({"mesh":0})", R"("attributes":{"POSITION":0})",
                              R"(,"extensionsUsed":["KHR_draco_mesh_compression"],
                                 "extensionsRequired":["KHR_draco_mesh_compression"])")) != "no error");
    CHECK(error_of(read_gltf(dir / "none.glb")) != "no error");
}

TEST_CASE("gltf: materials bring metal, roughness, normals, occlusion and emission") {
    const TempDir dir;
    // Occlusion and metallic-roughness in different pictures, of different sizes.
    const Picture occlusion{.width = 1, .height = 1, .rgba = {40, 1, 2, 255}};
    const Picture metal{.width = 2, .height = 1, .rgba = {9, 50, 60, 255, 9, 70, 80, 255}};
    REQUIRE(write_png(dir / "occlusion.png", occlusion));
    REQUIRE(write_png(dir / "metal.png", metal));
    std::string file = triangle_file(R"({"mesh":0})", R"("attributes":{"POSITION":0},"material":0)");
    file.insert(file.rfind('}'), R"(,"extensionsUsed":["KHR_materials_emissive_strength"],
        "materials":[{"name":"m","emissiveFactor":[1,0.5,0],"normalTexture":{"index":1},
            "extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":4}},
            "pbrMetallicRoughness":{"roughnessFactor":0.5,"metallicRoughnessTexture":{"index":1}},
            "occlusionTexture":{"index":0}}],
        "textures":[{"source":0},{"source":1}],
        "images":[{"uri":"occlusion.png"},{"uri":"metal.png"}])");
    const Result<cook::ImportedModel> model = read(dir, file);
    REQUIRE_MESSAGE(model, (model ? "" : model.error().to_string()));
    const ModelMaterial& material = model->materials.at(0);
    CHECK(material.metallic == 1.f); // the format's default
    CHECK(material.roughness == 0.5f);
    CHECK(material.emission == Vec3(4.f, 2.f, 0.f));
    CHECK(material.color_texture == kNone);
    const cook::ImportedPicture& surface = model->pictures.at(material.surface_texture);
    CHECK(surface.format == TextureFormat::Data);
    CHECK(surface.picture.at(0, 0) == std::array<uint8_t, 4>{40, 50, 60, 255});
    CHECK(surface.picture.at(1, 0) == std::array<uint8_t, 4>{40, 70, 80, 255});
    // The same picture with another use is another texture.
    CHECK(model->pictures.at(material.normal_texture).format == TextureFormat::Normal);
}
