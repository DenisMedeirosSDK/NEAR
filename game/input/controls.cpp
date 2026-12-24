#include "game/input/controls.h"

#include "data/serialize.h"

#include <utility>

namespace game {

nr::Result<void> nr_validate(const GamepadControls& controls) {
    if (!(controls.dead_zone >= 0.f && controls.dead_zone <= 0.9f)) {
        return nr::fail("dead_zone is {}; use 0..0.9", controls.dead_zone);
    }
    if (controls.move == controls.look) {
        return nr::fail("move and look use the same stick");
    }
    return {};
}

nr::Result<void> nr_validate(const Controls& controls) {
    if (controls.version != 1) {
        return nr::fail("version is {}; this build reads version 1", controls.version);
    }
    return {};
}

nr::Result<Controls> read_controls(std::string_view text, std::string_view source) {
    Controls controls;
    if (nr::Result<void> read = nr::data::read_text(text, source, controls); !read) {
        return std::unexpected(std::move(read).error());
    }
    return controls;
}

nr::Result<std::string> format_controls(std::string_view text, std::string_view source) {
    const nr::Result<Controls> controls = read_controls(text, source);
    if (!controls) {
        return std::unexpected(controls.error());
    }
    return nr::json::write(nr::data::write(*controls));
}

} // namespace game
