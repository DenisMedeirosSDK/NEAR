#pragma once

// assets/config/effects.json: which particles each thing that happens makes, as "effects/dust.json", or
// nothing. Apart from presentation, so that near_headless can check the file.

#include "core/error.h"
#include "data/reflect.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace game {

inline constexpr std::string_view kEffectsPath = "config/effects.json";

struct EffectBook {
    uint32_t version = 0;
    // Where the player is, and in its color when the effect asks for it.
    std::string player_jumped;
    std::string player_pushed;
    std::string player_fell;
    std::string crown_taken;
    std::string crown_dropped;
    std::string point_scored;
    std::string match_won; // on the winner
    std::string button_pressed;
};
NR_REFLECT(EffectBook, version, player_jumped, player_pushed, player_fell, crown_taken, crown_dropped,
           point_scored, match_won, button_pressed)
nr::Result<void> nr_validate(const EffectBook& book);

// All of them, in the order above.
std::array<const std::string*, 8> effects_of(const EffectBook& book);

// `assets` is where the effects must exist; `source` names the text in errors.
nr::Result<EffectBook> read_effect_book(const std::filesystem::path& assets, std::string_view text,
                                        std::string_view source);

// The text in canonical form.
nr::Result<std::string> format_effect_book(const std::filesystem::path& assets, std::string_view text,
                                           std::string_view source);

} // namespace game
