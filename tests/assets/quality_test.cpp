#include "assets/quality.h"
#include "core/file.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <ostream>
#include <string>
#include <string_view>

using namespace nr;
using namespace nr::assets;

namespace {

std::string error(std::string_view text) {
    const Result<QualityProfile> profile = read_quality(text, "quality.json");
    return profile ? std::string("no error") : profile.error().to_string();
}

} // namespace

TEST_CASE("quality: the project's file is valid, and gives less to each view when there are more") {
    const Result<std::string> text =
        read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets" / path_from_utf8(kQualityPath));
    REQUIRE(text);
    const Result<QualityProfile> profile = read_quality(*text, "quality.json");
    REQUIRE(profile);
    CHECK(&profile->of(1) == &profile->one_view);
    CHECK(&profile->of(2) == &profile->two_views);
    CHECK(&profile->of(3) == &profile->four_views);
    CHECK(&profile->of(4) == &profile->four_views);
    const auto pixels = [](const Quality& quality) {
        return quality.sun_cascades * quality.sun_shadow_size * quality.sun_shadow_size;
    };
    CHECK(pixels(profile->two_views) < pixels(profile->one_view));
    CHECK(pixels(profile->four_views) < pixels(profile->two_views));
    CHECK(profile->two_views.particles < profile->one_view.particles);
    CHECK(profile->four_views.particles < profile->two_views.particles);
}

TEST_CASE("quality: mistakes are named") {
    CHECK(error(R"({"version": 1})") == "no error");
    CHECK(error(R"({"version": 2})").find("version is 2") != std::string::npos);
    CHECK(error(R"({"version": 1, "one_view": {"sampels": 4}})").find("unknown field 'sampels'") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "one_view": {"sun_cascades": 5}})").find("from 0 to 4, got 5") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "one_view": {"particles": 2}})").find("particles goes from 0 to 1") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "one_view": {"sun_shadow_size": 4096}})").find("from 128 to 2048") !=
          std::string::npos);
}
