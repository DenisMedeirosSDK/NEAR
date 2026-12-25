#include "game/flow/flow.h"

#include "game/sim/bot.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/match.h"
#include "sim/fsm.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <span>
#include <string>
#include <utility>

namespace game {

namespace {

using nr::json::Value;

constexpr nr::Transition<Screen, FlowTrigger> kFlowTable[] = {
    {Screen::Title, FlowTrigger::Join, Screen::Lobby},
    {Screen::Title, FlowTrigger::Options, Screen::TitleOptions},
    {Screen::TitleOptions, FlowTrigger::Back, Screen::Title},
    {Screen::Lobby, FlowTrigger::Back, Screen::Title},
    {Screen::Lobby, FlowTrigger::Start, Screen::Playing},
    {Screen::Playing, FlowTrigger::Pause, Screen::Paused},
    {Screen::Playing, FlowTrigger::Finish, Screen::Results},
    {Screen::Paused, FlowTrigger::Resume, Screen::Playing},
    {Screen::Paused, FlowTrigger::Options, Screen::PauseOptions},
    {Screen::Paused, FlowTrigger::Leave, Screen::Title},
    {Screen::PauseOptions, FlowTrigger::Back, Screen::Paused},
    {Screen::Results, FlowTrigger::Again, Screen::Playing},
    {Screen::Results, FlowTrigger::Leave, Screen::Title},
};
static_assert(nr::valid_table(kFlowTable));

constexpr std::array kTitle{Item::Play, Item::Options, Item::Quit};
constexpr std::array kLobby{Item::Start, Item::Bots, Item::Back};
constexpr std::array kOptions{Item::Volume, Item::Effects, Item::Music, Item::Back};
constexpr std::array kPaused{Item::Resume, Item::Options, Item::Leave};
constexpr std::array kResults{Item::Again, Item::Leave};
constexpr std::array kGuestResults{Item::Leave};

std::span<const Item> items_of(Screen screen) {
    switch (screen) {
    case Screen::Title:
        return kTitle;
    case Screen::Lobby:
        return kLobby;
    case Screen::TitleOptions:
    case Screen::PauseOptions:
        return kOptions;
    case Screen::Paused:
        return kPaused;
    case Screen::Results:
        return kResults;
    case Screen::Playing:
        break;
    }
    return {};
}

const LocalPlayer* player_with(const LocalPlayers& players, uint32_t device) {
    const auto found = std::ranges::find(players.players(), std::optional(device), &LocalPlayer::device);
    return found != players.players().end() ? &*found : nullptr;
}

// The one of the slot's place to start, or white.
std::string color_of(const nr::World& world, uint8_t slot) {
    nr::Vec3 color{1.f};
    for (const auto [entity, start] : world.registry.view<const PlayerStart>().each()) {
        if (start.slot == slot) {
            color = start.color;
        }
    }
    const auto channel = [](float value) { return std::lround(std::clamp(value, 0.f, 1.f) * 255.f); };
    return std::format("#{:02x}{:02x}{:02x}", channel(color.x), channel(color.y), channel(color.z));
}

template <class E>
std::string name_of(E value) {
    std::string name;
    for (const auto& known : nr::reflect::enum_info<E>().values) {
        if (known.value == value) {
            name = nr::reflect::snake_case(known.name);
        }
    }
    return name;
}

} // namespace

Flow::Flow(Screen first, uint8_t bots, Settings settings)
    : screen_(first)
    , bots_(bots)
    , settings_(settings)
    , saved_(settings) {}

std::span<const Item> Flow::items() const {
    return screen_ == Screen::Results && side_ == Side::Guest ? kGuestResults : items_of(screen_);
}

Item Flow::item() const {
    const std::span<const Item> all = items();
    return all.empty() ? Item::None : all[selected_];
}

uint32_t Flow::slots_here() const {
    return ((1u << kMaxLocalPlayers) - 1u) & ~elsewhere_;
}

uint32_t Flow::bot_slots(const LocalPlayers& players) const {
    uint32_t free = slots_here() & ~players.slots();
    while (std::popcount(free) > bots_) {
        free &= free - 1; // the lowest
    }
    return free;
}

uint32_t Flow::free_slots(const LocalPlayers& players) const {
    return slots_here() & ~players.slots() & ~bot_slots(players);
}

void Flow::go(FlowTrigger trigger, Outcome& outcome, LocalPlayers& players) {
    const Screen before = screen_;
    if (!nr::advance(kFlowTable, screen_, trigger)) {
        return;
    }
    selected_ = 0;
    if (before == Screen::TitleOptions || before == Screen::PauseOptions) {
        selected_ = 1; // where the options are in both menus
        outcome.settings_changed = settings_ != saved_;
        saved_ = settings_;
    }
    if (screen_ == Screen::Title && before != Screen::TitleOptions) {
        players.clear();
        lost_ = 0;
        outcome.new_session = before != Screen::Lobby; // nobody played since the last one
    }
    if (before == Screen::Lobby && screen_ == Screen::Playing) {
        outcome.new_session = true; // so that the replay has only the match
    }
    again_ = trigger == FlowTrigger::Again;
}

bool Flow::may_use(uint32_t device, const LocalPlayers& players) const {
    const bool joined = player_with(players, device) != nullptr;
    switch (screen_) {
    case Screen::Title:
    case Screen::TitleOptions:
        return true;
    case Screen::Lobby:
        return joined;
    case Screen::Paused:
    case Screen::PauseOptions: {
        if (!owner_) {
            return true;
        }
        const LocalPlayer* owner = players.find(*owner_);
        const bool lost = owner == nullptr || !owner->device;
        // Somebody has to be able to go on without who lost the gamepad.
        return lost ? joined : owner->device == device;
    }
    case Screen::Results:
        return joined || std::ranges::none_of(players.players(), [](const LocalPlayer& player) {
                   return player.device.has_value();
               });
    case Screen::Playing:
        break;
    }
    return false;
}

void Flow::adjust(int32_t by, LocalPlayers& players) {
    const auto volume = [&](int32_t& value) { value = std::clamp(value + by, 0, kLoudest); };
    switch (item()) {
    case Item::Bots: {
        const int32_t free = std::popcount(slots_here() & ~players.slots());
        bots_ = static_cast<uint8_t>(std::clamp(int32_t{bots_} + by, 0, free));
        break;
    }
    case Item::Volume:
        volume(settings_.volume);
        break;
    case Item::Effects:
        volume(settings_.effects);
        break;
    case Item::Music:
        volume(settings_.music);
        break;
    default:
        break;
    }
}

void Flow::choose(const MenuPress& press, Outcome& outcome, LocalPlayers& players) {
    switch (item()) {
    case Item::Play:
        go(FlowTrigger::Join, outcome, players);
        players.join(press.device); // who chose it is the first to play
        break;
    case Item::Options:
        go(FlowTrigger::Options, outcome, players);
        break;
    case Item::Quit:
        outcome.quit = true;
        break;
    case Item::Start:
        go(FlowTrigger::Start, outcome, players);
        break;
    case Item::Back:
        go(FlowTrigger::Back, outcome, players);
        break;
    case Item::Resume:
        go(FlowTrigger::Resume, outcome, players);
        break;
    case Item::Leave:
        go(FlowTrigger::Leave, outcome, players);
        break;
    case Item::Again:
        go(FlowTrigger::Again, outcome, players);
        break;
    case Item::None:
    case Item::Bots:
    case Item::Volume:
    case Item::Effects:
    case Item::Music:
        break; // left and right change them
    }
}

void Flow::pause_for_the_lost(Outcome& outcome, LocalPlayers& players) {
    uint32_t lost = 0;
    for (const LocalPlayer& player : players.players()) {
        if (!player.device) {
            lost |= 1u << player.slot;
        }
    }
    // Who goes on without them is not stopped again.
    if (const uint32_t now = lost & ~lost_; now != 0 && screen_ == Screen::Playing) {
        owner_ = static_cast<uint8_t>(std::countr_zero(now));
        go(FlowTrigger::Pause, outcome, players);
    }
    lost_ = lost;
}

Flow::Outcome Flow::update(const nr::input::Devices& devices, float seconds, bool mouse_busy,
                           const nr::World& world, LocalPlayers& players) {
    Outcome outcome;
    const Screen before = screen_;
    pause_for_the_lost(outcome, players);
    const Match* match = find_match(world);
    const bool finished = match != nullptr && match->state == MatchState::Finished;
    again_ = again_ && finished;
    if (finished && !again_ && match->ticks > match->result_s * static_cast<int32_t>(nr::kTickRate)) {
        go(FlowTrigger::Finish, outcome, players);
    }
    if (screen_ == Screen::Results && side_ == Side::Guest && !finished) {
        go(FlowTrigger::Again, outcome, players); // who hosts started another one
    }
    for (const MenuPress& press : reader_.read(players.controls(), devices)) {
        const LocalPlayer* player = player_with(players, press.device);
        if (screen_ == Screen::Playing) {
            if (press.pause && before == Screen::Playing) {
                owner_ = player != nullptr ? std::optional(player->slot) : std::nullopt;
                go(FlowTrigger::Pause, outcome, players);
            }
            continue;
        }
        if (screen_ != before) {
            continue; // one screen for each press, whoever made it
        }
        if (screen_ == Screen::Lobby && player == nullptr) {
            if (press.back) {
                go(FlowTrigger::Back, outcome, players);
            } else if (press.joins && free_slots(players) == 0 && bots_ > 0) {
                --bots_; // a person goes before a bot
            }
            continue;
        }
        if (!may_use(press.device, players)) {
            continue;
        }
        const size_t count = items().size();
        if (press.back) {
            go(screen_ == Screen::Paused ? FlowTrigger::Resume : FlowTrigger::Back, outcome, players);
        } else if (press.pause) {
            go(screen_ == Screen::Paused ? FlowTrigger::Resume : FlowTrigger::Start, outcome, players);
        } else if (press.accept) {
            choose(press, outcome, players);
        } else if (press.up != press.down) {
            selected_ = (selected_ + (press.down ? 1 : count - 1)) % count;
        } else if (press.left != press.right) {
            adjust(press.right ? 1 : -1, players);
        }
    }
    players.set_open(slots_here() & ~bot_slots(players));
    const bool playing = screen_ == Screen::Playing;
    Joining joining = Joining::Nobody;
    if (playing || screen_ == Screen::Lobby) {
        joining = Joining::Anybody;
    } else if (screen_ != Screen::Title && screen_ != Screen::TitleOptions) {
        joining = Joining::Returning;
    }
    // The press that left a menu does not reach the game.
    players.update(
        devices, seconds,
        {.playing = playing && before == Screen::Playing, .mouse_busy = mouse_busy, .joining = joining});
    return outcome;
}

void Flow::commands(const nr::World& world, LocalPlayers& players, std::vector<nr::SlotCommand>& out) {
    out.clear();
    const bool goes_on = paused() && side_ != Side::Alone;
    if (screen_ != Screen::Playing && screen_ != Screen::Results && !goes_on) {
        return;
    }
    const std::span<const nr::SlotCommand> people = players.commands();
    out.assign(people.begin(), people.end());
    for (uint32_t left = bot_slots(players); left != 0; left &= left - 1) {
        const auto slot = static_cast<uint8_t>(std::countr_zero(left));
        out.push_back({slot, brains_.command(world, slot, false)});
    }
    if (out.empty()) {
        return;
    }
    const Match* match = find_match(world);
    if (match == nullptr) {
        return;
    }
    if (match->state == MatchState::Finished) {
        // Any button would start the next match, and that is for the menu to say.
        for (nr::SlotCommand& command : out) {
            command.command.buttons = 0;
        }
    }
    const bool enough = match->state == MatchState::Waiting && std::popcount(world.players.active) >= 2;
    const nr::SlotCommand& first = out.front();
    if (side_ != Side::Guest && (enough || again_) &&
        (world.players.current[first.slot].buttons & kStart) == 0) {
        out.front().command.buttons |= kStart; // it counts when it goes down
    }
}

Value Flow::describe(const nr::World& world, const LocalPlayers& players) const {
    Value data = Value::object();
    data.add("screen", Value::from_string(name_of(screen_)));
    data.add("item", Value::from_string(name_of(item())));
    data.add("bots", Value::from_int(bots_));
    data.add("volume", Value::from_int(settings_.volume));
    data.add("effects", Value::from_int(settings_.effects));
    data.add("music", Value::from_int(settings_.music));
    const std::span<const LocalPlayer> people = players.players();
    const LocalPlayer* owner = owner_ ? players.find(*owner_) : nullptr;
    const bool lost = owner != nullptr && !owner->device;
    data.add("owner", Value::from_int(owner_ ? *owner_ + 1 : 0));
    data.add("lost", Value::from_bool(lost));
    data.add("nobody", Value::from_bool(people.empty() && bots_ == 0));
    const uint32_t bots = bot_slots(players);
    Value& list = data.add("players", Value::array());
    for (uint8_t slot = 0; slot < kMaxLocalPlayers; ++slot) {
        std::string who = "free";
        if (const LocalPlayer* person = players.find(slot)) {
            who = !person->device ? "lost" : *person->device == 0 ? "keyboard" : "gamepad";
        } else if (((bots >> slot) & 1u) != 0) {
            who = "bot";
        }
        Value player = Value::object();
        player.add("number", Value::from_int(slot + 1));
        player.add("color", Value::from_string(color_of(world, slot)));
        player.add("who", Value::from_string(std::move(who)));
        list.push(std::move(player));
    }
    return data;
}

} // namespace game
