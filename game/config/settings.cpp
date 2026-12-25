#include "game/config/settings.h"

#include "core/file.h"
#include "data/json.h"
#include "data/serialize.h"

#include <string>
#include <system_error>
#include <utility>

namespace game {

nr::Result<void> nr_validate(const Settings& settings) {
    if (settings.version != 1) {
        return nr::fail("version must be 1, got {}", settings.version);
    }
    for (const int32_t volume : {settings.volume, settings.effects, settings.music}) {
        if (volume < 0 || volume > kLoudest) {
            return nr::fail("volume, effects and music go from 0 to {}, got {}", kLoudest, volume);
        }
    }
    if (settings.address.find_first_not_of("0123456789.") != std::string::npos) {
        return nr::fail("address must be one such as 192.168.0.10, got '{}'", settings.address);
    }
    return {};
}

nr::Result<Settings> load_settings(const std::filesystem::path& file) {
    Settings settings;
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        return settings;
    }
    const nr::Result<std::string> text = nr::read_text(file);
    if (!text) {
        return std::unexpected(text.error());
    }
    if (nr::Result<void> read = nr::data::read_text(*text, nr::path_to_utf8(file), settings); !read) {
        return std::unexpected(std::move(read).error());
    }
    return settings;
}

nr::Result<void> save_settings(const std::filesystem::path& file, const Settings& settings) {
    return nr::write_text_atomic(file, nr::json::write(nr::data::write(settings)));
}

} // namespace game
