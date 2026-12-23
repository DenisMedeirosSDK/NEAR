#include "support/reference.h"

#include "core/file.h"

#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <ostream>
#include <string>

namespace {

// "NVIDIA GeForce GTX 1060 6GB" -> "nvidia_geforce_gtx_1060_6gb".
std::string folder_name(std::string_view gpu) {
    std::string name;
    for (const char c : gpu) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            name += c;
        } else if (c >= 'A' && c <= 'Z') {
            name += static_cast<char>(c - 'A' + 'a');
        } else if (!name.empty() && name.back() != '_') {
            name += '_';
        }
    }
    return name;
}

bool updating() {
    const char* value = std::getenv("NEAR_UPDATE_IMAGES");
    return value != nullptr && std::string_view(value) == "1";
}

} // namespace

void check_reference(std::string_view name, const nr::render::Picture& picture, std::string_view gpu) {
    const std::filesystem::path root = nr::path_from_utf8(NEAR_SOURCE_DIR);
    const std::string file = std::string(name) + ".png";
    const std::filesystem::path folder = root / "tests" / "images" / folder_name(gpu);
    if (updating()) {
        REQUIRE(nr::render::write_png(folder / file, picture));
        MESSAGE("wrote " << nr::path_to_utf8(folder / file));
        return;
    }
    if (!std::filesystem::exists(folder)) {
        MESSAGE("skipped, no reference images for this GPU: " << nr::path_to_utf8(folder));
        return;
    }
    const nr::Result<nr::render::Picture> expected = nr::render::read_png(folder / file);
    REQUIRE_MESSAGE(expected, (expected ? "" : expected.error().to_string()));
    const nr::render::Comparison comparison = nr::render::compare(picture, *expected);
    if (!comparison.same) {
        const std::filesystem::path out = root / ".near" / "out" / "images";
        CHECK(nr::render::write_png(out / file, picture));
        if (comparison.difference.width > 0) {
            CHECK(
                nr::render::write_png(out / (std::string(name) + "_difference.png"), comparison.difference));
        }
        FAIL_CHECK(name << ": " << comparison.report << "; see .near/out/images/" << file);
    }
}
