#pragma once

// What the players hear. hear() decides it from the World, as numbers that tests and `near listen` can read;
// SoundPlayer gives it to the mixer.

#include "audio/music.h"
#include "audio/sounds.h"
#include "core/error.h"
#include "core/math.h"
#include "game/config/sounds.h"
#include "game/present/camera.h"
#include "game/present/extract.h"
#include "render/frame.h"
#include "sim/world.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace game {

// Someone who hears: a player of this screen, or the camera of the scene while nobody plays.
struct Ear {
    nr::Vec3 position{0.f};
    nr::Vec3 right = nr::kRight;
    uint8_t slot = 0;
};

// Ears are where the player's body is, and turn with its camera. The players without a body have none.
void player_ears(const nr::World& world, std::span<const PlayerLook> players, std::vector<Ear>& out);
Ear camera_ear(const nr::render::Camera& camera);

struct Heard {
    std::string_view event;        // the field of the SoundBook
    const SoundCue* cue = nullptr; // in the SoundBook
    float gain = 1.f;              // the cue's, less for the distance
    float pan = 0.f;               // -1 left, 1 right
    float pitch = 1.f;
    uint8_t slot = 0; // whose ear it is
};

// The sounds of the last tick, in the order of what happened. Each is heard once, by the ear closest to it:
// the loudspeakers are the same for everybody. What is out of range of all is left out. Replaces `out`.
void hear(const nr::World& world, const SoundBook& book, std::span<const Ear> ears, std::vector<Heard>& out);

// The music for how the World is now. A scene without a match has none.
const MusicCue& music_of(const nr::World& world, const SoundBook& book);

class SoundPlayer {
public:
    // Reads config/sounds.json and every sound in it. `sounds` and `music` must outlive it.
    static nr::Result<SoundPlayer> load(nr::audio::Sounds& sounds, nr::audio::Music& music, Folders folders);

    const SoundBook& book() const { return book_; }

    void play(std::span<const Heard> heard);
    void play(const MusicCue& cue);

    // The file of an asset changed: reads it again. False when it is not a sound in use. When the new one is
    // not valid, the old one stays.
    nr::Result<bool> reload(std::string_view path);

private:
    struct Loaded {
        std::string path;
        nr::audio::SoundId id;
    };

    SoundPlayer(nr::audio::Sounds& sounds, nr::audio::Music& music, Folders folders)
        : sounds_(&sounds)
        , music_(&music)
        , folders_(std::move(folders)) {}

    nr::Result<void> load_book();

    nr::audio::Sounds* sounds_;
    nr::audio::Music* music_;
    std::string playing_; // the music
    Folders folders_;
    SoundBook book_;
    std::vector<Loaded> loaded_; // a dozen
};

} // namespace game
