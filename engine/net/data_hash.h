#pragma once

#include "core/error.h"

#include <cstdint>
#include <filesystem>

namespace nr::net {

// Of what the simulation reads from the assets folder: every scene and prefab. Two machines with different
// ones would not see the same game. What only changes how it looks and sounds is left out.
Result<uint64_t> data_hash(const std::filesystem::path& assets);

} // namespace nr::net
