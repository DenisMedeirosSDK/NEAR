#include "assets/picture.h"
#include "core/file.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>

using namespace nr::assets;

namespace {

Picture gradient(uint32_t width, uint32_t height) {
    Picture picture{.width = width, .height = height, .rgba = {}};
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            for (const uint32_t value : {x * 3, y * 5, x + y, 255u}) {
                picture.rgba.push_back(static_cast<uint8_t>(value));
            }
        }
    }
    return picture;
}

} // namespace

TEST_CASE("picture: PNG keeps every pixel") {
    const TempDir folder;
    const Picture picture = gradient(40, 30);
    REQUIRE(write_png(folder / "a.png", picture));
    const nr::Result<Picture> read = read_png(folder / "a.png");
    REQUIRE(read);
    CHECK(read->width == 40);
    CHECK(read->height == 30);
    CHECK(read->rgba == picture.rgba);
}

TEST_CASE("picture: a file that is not a PNG is an error that suggests Git LFS") {
    const TempDir folder;
    REQUIRE(nr::write_text_atomic(folder / "a.png", "version https://git-lfs.github.com/spec/v1"));
    const nr::Result<Picture> read = read_png(folder / "a.png");
    REQUIRE_FALSE(read);
    CHECK(read.error().message.find("git lfs pull") != std::string::npos);
}

TEST_CASE("picture: comparison accepts rounding and refuses a visible change") {
    const Picture expected = gradient(100, 100);
    CHECK(compare(expected, expected).same);
    CHECK(compare(expected, expected).report.empty());

    Picture rounded = expected;
    for (uint8_t& value : rounded.rgba) {
        value = value < 255 ? static_cast<uint8_t>(value + 1) : value;
    }
    CHECK(compare(rounded, expected).same);

    // 20 pixels of 10000: twice what is allowed.
    Picture changed = expected;
    for (size_t x = 5; x < 25; ++x) {
        changed.rgba[(size_t{7} * 100 + x) * 4] ^= 0x80;
    }
    const Comparison comparison = compare(changed, expected);
    CHECK_FALSE(comparison.same);
    CHECK(comparison.report.find("20 pixels (0.20%)") != std::string::npos);
    CHECK(comparison.report.find("first at (5, 7)") != std::string::npos);
    CHECK(comparison.difference.at(5, 7) == std::array<uint8_t, 4>{255, 0, 0, 255});

    CHECK(compare(gradient(10, 10), expected).report == "size 10x10, expected 100x100");
}
