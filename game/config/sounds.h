#pragma once

// assets/config/sounds.json: which sound each thing that happens makes. Apart from presentation, so that
// near_headless can check the file.

#include "core/error.h"
#include "data/reflect.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace game {

inline constexpr std::string_view kSoundsPath = "config/sounds.json";

struct SoundCue {
    std::string sound;        // "sounds/jump.wav"; empty for silence
    float gain = 1.f;         // 1 is as recorded, up to 4
    float range = 0.f;        // meters until it is no longer heard; 0 is heard the same everywhere
    float pitch_spread = 0.f; // each time up to this much higher or lower, as in 0.1 for 10%
    uint8_t priority = 1;     // when there are too many, the highest stays
};
NR_REFLECT(SoundCue, sound, gain, range, pitch_spread, priority)
nr::Result<void> nr_validate(const SoundCue& cue);

// Plays around and around while the match is like that, one at a time.
struct MusicCue {
    std::string music; // "music/match.wav"; empty for silence
    float gain = 1.f;
};
NR_REFLECT(MusicCue, music, gain)
nr::Result<void> nr_validate(const MusicCue& cue);

struct SoundBook {
    uint32_t version = 0;
    MusicCue music_waiting; // before and after a match
    MusicCue music_match;   // from the countdown on
    // Where the player is.
    SoundCue player_jumped;
    SoundCue player_pushed;
    SoundCue player_fell;
    SoundCue crown_taken;
    SoundCue crown_dropped;
    SoundCue point_scored;
    SoundCue button_pressed;
    SoundCue door_moved; // starts to open or to close
    // Of the match, from no place.
    SoundCue countdown; // each second of it
    SoundCue match_started;
    SoundCue match_finished;
};
NR_REFLECT(SoundBook, version, music_waiting, music_match, player_jumped, player_pushed, player_fell,
           crown_taken, crown_dropped, point_scored, button_pressed, door_moved, countdown, match_started,
           match_finished)
nr::Result<void> nr_validate(const SoundBook& book);

// All of the sounds, in the order above.
std::array<const SoundCue*, 11> cues(const SoundBook& book);

// `assets` is where the sounds must exist; `source` names the text in errors.
nr::Result<SoundBook> read_sound_book(const std::filesystem::path& assets, std::string_view text,
                                      std::string_view source);

// The text in canonical form.
nr::Result<std::string> format_sound_book(const std::filesystem::path& assets, std::string_view text,
                                          std::string_view source);

} // namespace game
