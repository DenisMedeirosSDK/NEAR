#include "support/reference.h"

#include "core/file.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <ostream>
#include <string>

namespace {

// "NVIDIA GeForce GTX 1060 6GB" -> "nvidia_geforce_gtx_1060_6gb". What is in parentheses is the driver's, not
// the GPU's: "llvmpipe (LLVM 20.1.8, 256 bits)" -> "llvmpipe".
std::string folder_name(std::string_view gpu) {
    std::string name;
    for (const char c : gpu.substr(0, gpu.find(" ("))) {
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

void check_reference(std::string_view name, const nr::assets::Picture& picture, std::string_view gpu_name) {
    const std::filesystem::path root = nr::path_from_utf8(NEAR_SOURCE_DIR);
    const std::string file = std::string(name) + ".png";
    const std::filesystem::path folder = root / "tests" / "images" / folder_name(gpu_name);
    const std::filesystem::path out = root / ".near" / "out" / "images";
    if (updating()) {
        REQUIRE(nr::assets::write_png(folder / file, picture));
        MESSAGE("wrote " << nr::path_to_utf8(folder / file));
        return;
    }
    if (!std::filesystem::exists(folder)) {
        if (gpu::required()) {
            CHECK(nr::assets::write_png(out / file, picture));
            FAIL_CHECK("no reference images for this GPU; look at .near/out/images/"
                       << file << " and, if it is right, keep it in " << nr::path_to_utf8(folder));
            return;
        }
        MESSAGE("skipped, no reference images for this GPU: " << nr::path_to_utf8(folder));
        return;
    }
    const nr::Result<nr::assets::Picture> expected = nr::assets::read_png(folder / file);
    if (!expected) {
        CHECK(nr::assets::write_png(out / file, picture));
        FAIL_CHECK(name << ": no reference (" << expected.error().to_string()
                        << "); look at .near/out/images/" << file << " and, if it is right, keep it in "
                        << nr::path_to_utf8(folder));
        return;
    }
    const nr::assets::Comparison comparison = nr::assets::compare(picture, *expected);
    if (!comparison.same) {
        CHECK(nr::assets::write_png(out / file, picture));
        if (comparison.difference.width > 0) {
            CHECK(
                nr::assets::write_png(out / (std::string(name) + "_difference.png"), comparison.difference));
        }
        FAIL_CHECK(name << ": " << comparison.report << "; see .near/out/images/" << file);
    }
}
