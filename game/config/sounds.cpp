#include "game/config/sounds.h"

#include "core/file.h"
#include "data/serialize.h"

#include <utility>
#include <vector>

namespace game {

nr::Result<void> nr_validate(const SoundCue& cue) {
    if (!cue.sound.empty() && (!cue.sound.starts_with("sounds/") || !cue.sound.ends_with(".wav"))) {
        return nr::fail("sound is a .wav in sounds/, as in \"sounds/jump.wav\"; got '{}'", cue.sound);
    }
    if (!(cue.gain >= 0.f && cue.gain <= 4.f)) {
        return nr::fail("gain goes from 0 to 4, got {}", cue.gain);
    }
    if (!(cue.range >= 0.f && cue.range <= 1000.f)) {
        return nr::fail("range goes from 0 to 1000 meters, got {}", cue.range);
    }
    if (!(cue.pitch_spread >= 0.f && cue.pitch_spread <= 0.5f)) {
        return nr::fail("pitch_spread goes from 0 to 0.5, got {}", cue.pitch_spread);
    }
    return {};
}

nr::Result<void> nr_validate(const MusicCue& cue) {
    if (!cue.music.empty() && (!cue.music.starts_with("music/") || !cue.music.ends_with(".wav"))) {
        return nr::fail("music is a .wav in music/, as in \"music/match.wav\"; got '{}'", cue.music);
    }
    if (!(cue.gain >= 0.f && cue.gain <= 4.f)) {
        return nr::fail("gain goes from 0 to 4, got {}", cue.gain);
    }
    return {};
}

nr::Result<void> nr_validate(const SoundBook& book) {
    if (book.version != 1) {
        return nr::fail("version is {}; this build reads version 1", book.version);
    }
    return {};
}

std::array<const SoundCue*, 11> cues(const SoundBook& book) {
    return {&book.player_jumped, &book.player_pushed, &book.player_fell,    &book.crown_taken,
            &book.crown_dropped, &book.point_scored,  &book.button_pressed, &book.door_moved,
            &book.countdown,     &book.match_started, &book.match_finished};
}

nr::Result<SoundBook> read_sound_book(const std::filesystem::path& assets, std::string_view text,
                                      std::string_view source) {
    SoundBook book;
    if (nr::Result<void> read = nr::data::read_text(text, source, book); !read) {
        return std::unexpected(std::move(read).error());
    }
    std::vector<std::string_view> files{book.music_waiting.music, book.music_match.music};
    for (const SoundCue* cue : cues(book)) {
        files.push_back(cue->sound);
    }
    for (const std::string_view file : files) {
        if (!file.empty() && !std::filesystem::is_regular_file(assets / nr::path_from_utf8(file))) {
            return nr::fail("{}: asset '{}' not found in {}", source, file, nr::path_to_utf8(assets));
        }
    }
    return book;
}

nr::Result<std::string> format_sound_book(const std::filesystem::path& assets, std::string_view text,
                                          std::string_view source) {
    const nr::Result<SoundBook> book = read_sound_book(assets, text, source);
    if (!book) {
        return std::unexpected(book.error());
    }
    // Only what differs from the defaults, as in scenes.
    const SoundBook defaults;
    return nr::json::write(nr::data::write(*book, &defaults));
}

} // namespace game
