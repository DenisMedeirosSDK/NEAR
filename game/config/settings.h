#pragma once

// What the people of this machine chose in the menus, kept from one time to the next. Not an asset:
// near run keeps it in .near/settings.json.

#include "core/error.h"
#include "data/reflect.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace game {

inline constexpr int32_t kLoudest = 10;

struct Settings {
    uint32_t version = 1;
    // 0 is silence, and kLoudest as recorded.
    int32_t volume = kLoudest; // of everything
    int32_t effects = kLoudest;
    int32_t music = kLoudest;
    std::string address; // the last one typed to join a game, or empty

    bool operator==(const Settings&) const = default;
};
NR_REFLECT(Settings, version, volume, effects, music, address)
nr::Result<void> nr_validate(const Settings& settings);

// The defaults when there is no file yet.
nr::Result<Settings> load_settings(const std::filesystem::path& file);
nr::Result<void> save_settings(const std::filesystem::path& file, const Settings& settings);

} // namespace game
