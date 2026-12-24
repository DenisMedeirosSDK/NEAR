#pragma once

#include "core/error.h"
#include "data/json.h"
#include "sim/world.h"

#include <string>
#include <string_view>

namespace nr {

// Scene files (docs/ARQUITETURA.md, section 5): {"version": 1, "entities": {"name": {components}}}. An entity
// may name a prefab ("prefab": "prefabs/crate.json") and override its fields; World::assets must be set then.
Result<void> load_scene(World& world, const json::Value& scene, std::string_view source);
Result<void> load_scene_text(World& world, std::string_view text, std::string_view source);

// The canonical scene file of the World's state: entities sorted by name, components in schema order, and
// only what differs from the prefab or from the defaults. Loading a canonical file and saving it gives the
// same bytes, so saving without changes never shows up in a diff.
json::Value save_scene(const World& world);

// The canonical text of a scene or prefab file, or the error that stops it from loading. What near check
// compares each file in assets/ with.
Result<std::string> format_scene(const Schema& schema, Assets& assets, std::string_view text,
                                 std::string_view source);
Result<std::string> format_prefab(const Schema& schema, Assets& assets, std::string_view text,
                                  std::string_view source);

// Whole state as JSON for `near sim --dump`: tick, state hash, and every component of every entity, sorted
// by name.
json::Value dump_world(const World& world);

} // namespace nr
