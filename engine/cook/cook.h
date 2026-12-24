#pragma once

// Turns the sources in assets/ into what the game reads (assets/cooked.h). Only tools and tests link this
// module: the importers stay out of the game.

#include "core/error.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nr::cook {

struct Report {
    std::vector<std::string> cooked;  // logical paths
    std::vector<std::string> removed; // their source is gone
    std::vector<Error> errors;        // one for each asset that could not be cooked; the others were
    uint32_t current = 0;             // already up to date
};

// Cooks what changed since the last time: the content of a source, of the files next to it that it uses, or
// the way it is cooked. A damaged cooked file is made again. Folders whose name starts with "_" are skipped.
// Several processes may cook to the same folder at once.
Result<Report> cook(const std::filesystem::path& assets, const std::filesystem::path& output,
                    bool force = false);

} // namespace nr::cook
