#pragma once

#include "core/error.h"
#include "data/json.h"
#include "sim/world.h"

#include <string_view>

namespace nr {

// Scene files (docs/ARQUITETURA.md, section 5): {"version": 1, "entities": {"name": {components}}}.
Result<void> load_scene(World& world, const json::Value& scene, std::string_view source);
Result<void> load_scene_text(World& world, std::string_view text, std::string_view source);

// Whole state as JSON for `near sim --dump`: tick, state hash, and every component of every entity, sorted
// by name.
json::Value dump_world(const World& world);

} // namespace nr
