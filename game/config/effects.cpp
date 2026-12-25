#include "game/config/effects.h"

#include "core/file.h"
#include "data/serialize.h"

#include <utility>

namespace game {

nr::Result<void> nr_validate(const EffectBook& book) {
    if (book.version != 1) {
        return nr::fail("version is {}; this build reads version 1", book.version);
    }
    for (const std::string* path : effects_of(book)) {
        if (!path->empty() && (!path->starts_with("effects/") || !path->ends_with(".json"))) {
            return nr::fail("an effect is a .json in effects/, as in \"effects/dust.json\"; got '{}'", *path);
        }
    }
    return {};
}

std::array<const std::string*, 8> effects_of(const EffectBook& book) {
    return {&book.player_jumped, &book.player_pushed, &book.player_fell, &book.crown_taken,
            &book.crown_dropped, &book.point_scored,  &book.match_won,   &book.button_pressed};
}

nr::Result<EffectBook> read_effect_book(const std::filesystem::path& assets, std::string_view text,
                                        std::string_view source) {
    EffectBook book;
    if (nr::Result<void> read = nr::data::read_text(text, source, book); !read) {
        return std::unexpected(std::move(read).error());
    }
    for (const std::string* path : effects_of(book)) {
        if (!path->empty() && !std::filesystem::is_regular_file(assets / nr::path_from_utf8(*path))) {
            return nr::fail("{}: asset '{}' not found in {}", source, *path, nr::path_to_utf8(assets));
        }
    }
    return book;
}

nr::Result<std::string> format_effect_book(const std::filesystem::path& assets, std::string_view text,
                                           std::string_view source) {
    const nr::Result<EffectBook> book = read_effect_book(assets, text, source);
    if (!book) {
        return std::unexpected(book.error());
    }
    // Only what differs from the defaults, as in scenes.
    const EffectBook defaults;
    return nr::json::write(nr::data::write(*book, &defaults));
}

} // namespace game
