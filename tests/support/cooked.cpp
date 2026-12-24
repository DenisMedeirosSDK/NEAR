#include "support/cooked.h"

#include "cook/cook.h"

#include <doctest/doctest.h>

#include <ostream>

std::filesystem::path cooked_assets() {
    static const std::filesystem::path folder = [] {
        const std::filesystem::path root(NEAR_SOURCE_DIR);
        std::filesystem::path output = root / ".near/cooked";
        const nr::Result<nr::cook::Report> report = nr::cook::cook(root / "assets", output);
        REQUIRE(report);
        for (const nr::Error& error : report->errors) {
            FAIL_CHECK(error.to_string());
        }
        return output;
    }();
    return folder;
}

game::Folders asset_folders() {
    return {.assets = std::filesystem::path(NEAR_SOURCE_DIR) / "assets", .cooked = cooked_assets()};
}
