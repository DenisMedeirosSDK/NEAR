#include "assets/material.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>

using namespace nr;
using namespace nr::assets;

namespace {

const std::filesystem::path kAssets = std::filesystem::path(NEAR_SOURCE_DIR) / "assets";

std::string error_of(std::string_view text) {
    const Result<MaterialFile> material = read_material(kAssets, text, "materials/x.json");
    return material ? "no error" : material.error().to_string();
}

} // namespace

TEST_CASE("material: a file says what differs from the defaults") {
    const Result<MaterialFile> gold =
        read_material(kAssets, R"({"version": 1, "color": [1, 0.8, 0.4], "metallic": 1})", "gold.json");
    REQUIRE(gold);
    CHECK(gold->color == Vec3(1.f, 0.8f, 0.4f));
    CHECK(gold->metallic == 1.f);
    CHECK(gold->roughness == MaterialFile{}.roughness);
    const Result<std::string> written =
        format_material(kAssets, R"({"metallic": 1.0, "version": 1, "roughness": 0.6})", "gold.json");
    REQUIRE(written);
    CHECK(*written == "{\n  \"version\": 1,\n  \"metallic\": 1\n}\n");
}

TEST_CASE("material: mistakes say where they are and what is accepted") {
    const auto says = [](std::string_view text, std::string_view expected) {
        const std::string error = error_of(text);
        CAPTURE(error);
        CHECK(error.find(expected) != std::string::npos);
        CHECK(error.find("materials/x.json") != std::string::npos);
    };
    says(R"({"version": 1, "rougness": 0.5})", "roughness"); // lists the fields that exist
    says(R"({"version": 1,
             "roughness": 1.5})",
         "roughness goes from 0 to 1");
    says(R"({"version": 1, "tile_meters": -1})", "tile_meters goes from 0 to 1000");
    says(R"({"version": 2})", "version 1");
    says(R"({"version": 1, "color": [1, 2, 0]})", "0 to 1");
    says(R"({"version": 1, "color_texture": "textures/none.png"})", "not found");
    says(R"({"version": 1, "normal_texture": "textures/tiles.png"})", "_normal");
    says(R"({"version": 1, "surface_texture": "textures/tiles_normal.png"})", "_surface");
    says(R"({"version": 1, "color_texture": "textures/tiles_normal.png"})", "not a color");
}
