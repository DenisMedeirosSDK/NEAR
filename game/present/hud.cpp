#include "game/present/hud.h"

#include "core/file.h"
#include "game/sim/components.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "sim/components.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace game {

namespace {

using nr::json::Value;

constexpr std::string_view kPlayer = "ui/hud.rml";
constexpr std::string_view kMenu = "ui/menu.rml";
constexpr std::string_view kNotes = "ui/notes.rml";

std::string color_of(const nr::World& world, nr::Entity player) {
    const auto* visual = world.registry.try_get<nr::Visual>(player);
    if (visual == nullptr) {
        return "#ffffff";
    }
    const auto channel = [](float value) { return std::lround(std::clamp(value, 0.f, 1.f) * 255.f); };
    return std::format("#{:02x}{:02x}{:02x}", channel(visual->color.x), channel(visual->color.y),
                       channel(visual->color.z));
}

// Of a time that ends, so that 0 shows only when it is over.
int32_t seconds_left(int32_t ticks) {
    const auto rate = static_cast<int32_t>(nr::kTickRate);
    return (std::max(ticks, 0) + rate - 1) / rate;
}

Value players_data(const nr::World& world, uint8_t own_slot) {
    Value players = Value::array();
    for (const nr::Entity entity : players_by_slot(world)) {
        if (entity == nr::kNoEntity) {
            continue;
        }
        const uint8_t slot = world.registry.get<PlayerControlled>(entity).slot;
        const auto* score = world.registry.try_get<Score>(entity);
        Value player = Value::object();
        player.add("color", Value::from_string(color_of(world, entity)));
        player.add("points", Value::from_int(score != nullptr ? score->points : 0));
        player.add("own", Value::from_bool(slot == own_slot));
        player.add("crown", Value::from_bool(has_crown(world, entity)));
        players.push(std::move(player));
    }
    return players;
}

// The whole frame, for a document that is not of one player.
nr::ui::Place whole(nr::platform::Extent size) {
    return {.width = static_cast<int32_t>(size.width),
            .height = static_cast<int32_t>(size.height),
            .scale = nr::ui::scale_for(std::min(size.width, size.height))};
}

nr::ui::Place place_of(const nr::render::View& view, nr::platform::Extent size) {
    const auto width = static_cast<float>(size.width);
    const auto height = static_cast<float>(size.height);
    nr::ui::Place place{.x = static_cast<int32_t>(std::lround(view.rect.x * width)),
                        .y = static_cast<int32_t>(std::lround(view.rect.y * height)),
                        .width = static_cast<int32_t>(std::lround(view.rect.width * width)),
                        .height = static_cast<int32_t>(std::lround(view.rect.height * height))};
    // A narrow view of 2 players would not fit what a wide one of the same height does.
    place.scale = nr::ui::scale_for(static_cast<uint32_t>(std::min(place.width, place.height)));
    return place;
}

// The members and their types, with nothing to say.
Value nothing_said() {
    Value data = Value::object();
    data.add("waiting", Value::from_bool(false));
    data.add("countdown", Value::from_int(0));
    data.add("clock", Value::from_string(""));
    data.add("starting", Value::from_bool(false));
    data.add("respawn", Value::from_int(0));
    data.add("won", Value::from_bool(false));
    data.add("winner", Value::from_int(0));
    data.add("winner_color", Value::from_string("#ffffff"));
    data.add("players", Value::array());
    return data;
}

// All that the document can say, at once. For digits 0 to 9 it goes through every word and every digit of
// each size of letters.
Value everything_said(int32_t digit, int32_t countdown) {
    const bool alone = digit % 2 == 0; // some words are only for who is
    Value data = Value::object();
    data.add("waiting", Value::from_bool(true));
    data.add("countdown", Value::from_int(std::min(digit, countdown)));
    data.add("clock", Value::from_string(std::format("{0}:{0}{0}", digit)));
    data.add("starting", Value::from_bool(true));
    data.add("respawn", Value::from_int(digit));
    data.add("won", Value::from_bool(alone));
    data.add("winner", Value::from_int(digit / 2 % 4 + 1));
    data.add("winner_color", Value::from_string("#ffffff"));
    Value& players = data.add("players", Value::array());
    for (const bool own : {true, false}) {
        if (own || !alone) {
            Value player = Value::object();
            player.add("color", Value::from_string("#ffffff"));
            player.add("points", Value::from_int(own ? digit : digit * 11 - 1)); // 10, 32, 54, 76, 98
            player.add("own", Value::from_bool(own));
            player.add("crown", Value::from_bool(true));
            players.push(std::move(player));
        }
    }
    return data;
}

Value notes_data(std::string_view notice, std::span<const std::string> problems) {
    Value data = Value::object();
    data.add("notice", Value::from_string(std::string(notice)));
    Value& list = data.add("problems", Value::array());
    for (const std::string& problem : problems) {
        list.push(Value::from_string(problem));
    }
    return data;
}

} // namespace

Value hud_data(const nr::World& world, uint8_t slot) {
    const Match& match = *find_match(world);
    const auto rate = static_cast<int32_t>(nr::kTickRate);
    const nr::Entity player = players_by_slot(world)[slot];
    const auto* controlled = world.registry.try_get<PlayerControlled>(player);
    const auto* winner = world.registry.try_get<PlayerControlled>(match.winner);
    const bool playing = match.state == MatchState::Playing;
    const bool finished = match.state == MatchState::Finished;
    const int32_t left = seconds_left(match.time_limit_s * rate - match.ticks);

    Value data = Value::object();
    data.add("waiting", Value::from_bool(match.state == MatchState::Waiting));
    data.add("countdown", Value::from_int(match.state == MatchState::Countdown
                                              ? seconds_left(match.countdown_s * rate - match.ticks)
                                              : 0));
    data.add("clock",
             Value::from_string(playing ? std::format("{}:{:02}", left / 60, left % 60) : std::string()));
    data.add("starting", Value::from_bool(playing && match.ticks < rate));
    data.add("respawn", Value::from_int(
                            controlled != nullptr && !finished ? seconds_left(controlled->respawn_wait) : 0));
    data.add("won", Value::from_bool(finished && winner != nullptr && match.winner == player));
    data.add("winner", Value::from_int(finished && winner != nullptr ? winner->slot + 1 : 0));
    data.add("winner_color", Value::from_string(color_of(world, match.winner)));
    data.add("players", players_data(world, slot));
    return data;
}

nr::Result<Hud::Documents> Hud::open_all() const {
    Documents documents;
    const Value player = nothing_said(); // until the first drawing
    for (std::unique_ptr<nr::ui::Document>& document : documents.players) {
        nr::Result<std::unique_ptr<nr::ui::Document>> opened = ui_->open(kPlayer, player, {});
        if (!opened) {
            return std::unexpected(std::move(opened).error());
        }
        document = std::move(*opened);
    }
    if (menu_) {
        nr::Result<std::unique_ptr<nr::ui::Document>> menu = ui_->open(kMenu, *menu_, {});
        if (!menu) {
            return std::unexpected(std::move(menu).error());
        }
        documents.menu = std::move(*menu);
    }
    nr::Result<std::unique_ptr<nr::ui::Document>> notes = ui_->open(kNotes, notes_data("", {}), {});
    if (!notes) {
        return std::unexpected(std::move(notes).error());
    }
    documents.notes = std::move(*notes);
    return documents;
}

nr::Result<Hud> Hud::open(nr::ui::Ui& ui) {
    Hud hud(ui);
    nr::Result<Documents> documents = hud.open_all();
    if (!documents) {
        return std::unexpected(std::move(documents).error());
    }
    hud.documents_ = std::move(*documents);
    return hud;
}

nr::Result<bool> Hud::reload(std::string_view path) {
    if (ui_->reload_picture(path)) {
        return true;
    }
    if (!path.ends_with(".rml") && !path.ends_with(".rcss")) {
        return false;
    }
    nr::Result<Documents> documents = open_all();
    if (!documents) {
        return std::unexpected(std::move(documents).error());
    }
    documents_ = std::move(*documents);
    prepared_ = 0.f;
    return true;
}

// RmlUi draws the letters of a size in pages, each when something on it is first written. With the dark edge,
// a page of the countdown takes 80 ms on a whole screen: a player would see the game stop.
void Hud::prepare_letters(nr::ui::Document& document, int32_t countdown) {
    nr::render::UiLayer unseen;
    for (int32_t digit = 0; digit < 10; ++digit) {
        document.set_data(everything_said(digit, countdown));
        document.draw(unseen);
    }
}

void Hud::draw(const nr::World& world, std::span<const nr::render::View> views, nr::platform::Extent size,
               nr::render::UiLayer& out) {
    const Match* match = find_match(world);
    if (match == nullptr) {
        return;
    }
    for (const nr::render::View& view : views) {
        nr::ui::Document& document = *documents_.players[view.slot];
        const nr::ui::Place place = place_of(view, size);
        document.place(place);
        if (place.scale != prepared_) {
            prepare_letters(document, match->countdown_s);
            prepared_ = place.scale;
        }
        document.set_data(hud_data(world, view.slot));
        document.draw(out);
    }
}

nr::Result<void> Hud::open_menu(const Value& data) {
    nr::Result<std::unique_ptr<nr::ui::Document>> menu = ui_->open(kMenu, data, {});
    if (!menu) {
        return std::unexpected(std::move(menu).error());
    }
    documents_.menu = std::move(*menu);
    menu_ = data;
    return {};
}

void Hud::draw_menu(const Value& data, nr::platform::Extent size, nr::render::UiLayer& out) {
    documents_.menu->place(whole(size));
    documents_.menu->set_data(data);
    documents_.menu->draw(out);
}

void Hud::draw_notes(std::string_view notice, std::span<const std::string> problems,
                     nr::platform::Extent size, nr::render::UiLayer& out) {
    if (notice.empty() && problems.empty()) {
        return;
    }
    documents_.notes->place(whole(size));
    documents_.notes->set_data(notes_data(notice, problems));
    documents_.notes->draw(out);
}

} // namespace game
