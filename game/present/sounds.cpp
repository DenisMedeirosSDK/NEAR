#include "game/present/sounds.h"

#include "assets/cooked.h"
#include "core/file.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "sim/components.h"
#include "sim/rng.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace game {
namespace {

constexpr float kWidest = 0.85f; // pan of what is exactly at one side: the other ear hears it too
constexpr float kNoSide = 1.f;   // meters; closer than this, the side fades out

struct Emitter {
    const nr::World& world;
    std::span<const Ear> ears;
    std::vector<Heard>& out;

    // From no place.
    void play(std::string_view event, const SoundCue& cue) const { add(event, cue, {.gain = cue.gain}); }

    void play_at(std::string_view event, const SoundCue& cue, nr::Entity where) const {
        const auto* transform = world.registry.try_get<nr::Transform>(where);
        if (cue.range <= 0.f || transform == nullptr) {
            play(event, cue);
            return;
        }
        const Ear* closest = nullptr;
        float distance = cue.range;
        for (const Ear& ear : ears) {
            if (const float far_away = glm::distance(ear.position, transform->position);
                far_away < distance) {
                closest = &ear;
                distance = far_away;
            }
        }
        if (closest == nullptr) {
            return;
        }
        const float left = 1.f - distance / cue.range;
        const nr::Vec3 way = transform->position - closest->position;
        add(event, cue,
            {.gain = cue.gain * left * left,
             .pan = kWidest * glm::dot(way, closest->right) / std::max(distance, kNoSide),
             .slot = closest->slot});
    }

private:
    void add(std::string_view event, const SoundCue& cue, Heard heard) const {
        if (cue.sound.empty() || heard.gain <= 0.f) {
            return;
        }
        heard.event = event;
        heard.cue = &cue;
        // Not the World's: hearing does not change the game. The same tick always sounds the same.
        nr::Rng rng(world.tick, out.size());
        heard.pitch = 1.f + rng.range(-1.f, 1.f) * cue.pitch_spread;
        out.push_back(heard);
    }
};

bool counts_a_second(const nr::World& world) {
    const Match* match = find_match(world);
    constexpr auto kSecond = static_cast<int32_t>(nr::kTickRate);
    return match != nullptr && match->state == MatchState::Countdown &&
           match->ticks < match->countdown_s * kSecond && match->ticks % kSecond == 0;
}

} // namespace

void player_ears(const nr::World& world, std::span<const PlayerLook> players, std::vector<Ear>& out) {
    out.clear();
    const auto bodies = players_by_slot(world);
    for (const PlayerLook& player : players) {
        if (const nr::Entity body = bodies[player.slot]; body != nr::kNoEntity) {
            out.push_back({.position = world.registry.get<nr::Transform>(body).position,
                           .right = nr::quat_from_axis_angle(nr::kUp, player.yaw) * nr::kRight,
                           .slot = player.slot});
        }
    }
}

Ear camera_ear(const nr::render::Camera& camera) {
    return {.position = camera.position, .right = camera.rotation * nr::kRight};
}

void hear(const nr::World& world, const SoundBook& book, std::span<const Ear> ears, std::vector<Heard>& out) {
    out.clear();
    const Emitter emitter{.world = world, .ears = ears, .out = out};
    for (const nr::Event<PlayerJumped>& event : nr::events<PlayerJumped>(world)) {
        emitter.play_at("player_jumped", book.player_jumped, event.data.player);
    }
    for (const nr::Event<PlayerPushed>& event : nr::events<PlayerPushed>(world)) {
        emitter.play_at("player_pushed", book.player_pushed, event.data.player);
    }
    for (const nr::Event<PlayerFell>& event : nr::events<PlayerFell>(world)) {
        emitter.play_at("player_fell", book.player_fell, event.data.player);
    }
    for (const nr::Event<CrownTaken>& event : nr::events<CrownTaken>(world)) {
        emitter.play_at("crown_taken", book.crown_taken, event.data.player);
    }
    for (const nr::Event<CrownDropped>& event : nr::events<CrownDropped>(world)) {
        emitter.play_at("crown_dropped", book.crown_dropped, event.data.player);
    }
    for (const nr::Event<PointScored>& event : nr::events<PointScored>(world)) {
        emitter.play_at("point_scored", book.point_scored, event.data.player);
    }
    for (const nr::Event<ButtonPressed>& event : nr::events<ButtonPressed>(world)) {
        emitter.play_at("button_pressed", book.button_pressed, event.data.button);
    }
    for (const nr::Event<DoorChanged>& event : nr::events<DoorChanged>(world)) {
        if (event.data.state == DoorState::Opening || event.data.state == DoorState::Closing) {
            emitter.play_at("door_moved", book.door_moved, event.data.door);
        }
    }
    if (counts_a_second(world)) {
        emitter.play("countdown", book.countdown);
    }
    for (const nr::Event<MatchChanged>& event : nr::events<MatchChanged>(world)) {
        if (event.data.state == MatchState::Playing) {
            emitter.play("match_started", book.match_started);
        } else if (event.data.state == MatchState::Finished) {
            emitter.play("match_finished", book.match_finished);
        }
    }
}

const MusicCue& music_of(const nr::World& world, const SoundBook& book) {
    static const MusicCue silence;
    const Match* match = find_match(world);
    if (match == nullptr) {
        return silence;
    }
    const bool playing = match->state == MatchState::Countdown || match->state == MatchState::Playing;
    return playing ? book.music_match : book.music_waiting;
}

nr::Result<SoundPlayer> SoundPlayer::load(nr::audio::Sounds& sounds, nr::audio::Music& music,
                                          Folders folders) {
    SoundPlayer player(sounds, music, std::move(folders));
    if (nr::Result<void> loaded = player.load_book(); !loaded) {
        return std::unexpected(std::move(loaded).error());
    }
    return player;
}

nr::Result<void> SoundPlayer::load_book() {
    const nr::Result<std::string> text = nr::read_text(folders_.assets / nr::path_from_utf8(kSoundsPath));
    if (!text) {
        return std::unexpected(text.error());
    }
    nr::Result<SoundBook> book = read_sound_book(folders_.assets, *text, kSoundsPath);
    if (!book) {
        return std::unexpected(std::move(book).error());
    }
    for (const SoundCue* cue : cues(*book)) {
        if (cue->sound.empty() || std::ranges::contains(loaded_, cue->sound, &Loaded::path)) {
            continue;
        }
        nr::Result<nr::assets::Sound> sound = nr::assets::load_sound(folders_.cooked, cue->sound);
        if (!sound) {
            return std::unexpected(std::move(sound).error());
        }
        loaded_.push_back({.path = cue->sound, .id = sounds_->add(std::move(*sound))});
    }
    for (const std::string& music : {book->music_waiting.music, book->music_match.music}) {
        // It is read while it plays; here, only whether it can be.
        if (nr::Result<nr::assets::SoundFile> file = nr::assets::SoundFile::open(folders_.cooked, music);
            !music.empty() && !file) {
            return std::unexpected(std::move(file).error());
        }
    }
    book_ = std::move(*book);
    return {};
}

void SoundPlayer::play(const MusicCue& cue) {
    music_->play(cue.music, cue.gain);
    if (playing_ != cue.music) {
        playing_ = cue.music;
    }
}

void SoundPlayer::play(std::span<const Heard> heard) {
    for (const Heard& one : heard) {
        const auto found = std::ranges::find(loaded_, one.cue->sound, &Loaded::path);
        if (found != loaded_.end()) {
            sounds_->play(
                found->id,
                {.gain = one.gain, .pan = one.pan, .pitch = one.pitch, .priority = one.cue->priority});
        }
    }
}

nr::Result<bool> SoundPlayer::reload(std::string_view path) {
    if (path == kSoundsPath) {
        return load_book().transform([] { return true; });
    }
    if (path == book_.music_waiting.music || path == book_.music_match.music) {
        if (nr::Result<nr::assets::SoundFile> file = nr::assets::SoundFile::open(folders_.cooked, path);
            !file) {
            return std::unexpected(std::move(file).error());
        }
        if (path == playing_) {
            music_->again();
        }
        return true;
    }
    const auto found = std::ranges::find(loaded_, path, &Loaded::path);
    if (found == loaded_.end()) {
        return false;
    }
    nr::Result<nr::assets::Sound> sound = nr::assets::load_sound(folders_.cooked, path);
    if (!sound) {
        return std::unexpected(std::move(sound).error());
    }
    sounds_->replace(found->id, std::move(*sound));
    return true;
}

} // namespace game
