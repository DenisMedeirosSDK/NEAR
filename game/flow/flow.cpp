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
#include <string_view>
#include <utility>

namespace game {

namespace {

using nr::json::Value;

constexpr nr::Transition<Screen, FlowTrigger> kFlowTable[] = {
    {Screen::Title, FlowTrigger::Join, Screen::Lobby},
    {Screen::Title, FlowTrigger::Options, Screen::TitleOptions},
    {Screen::Title, FlowTrigger::Network, Screen::Network},
    {Screen::Network, FlowTrigger::Back, Screen::Title},
    {Screen::Network, FlowTrigger::Join, Screen::Lobby},
    {Screen::Network, FlowTrigger::Address, Screen::Address},
    {Screen::Network, FlowTrigger::Connect, Screen::Connecting},
    {Screen::Address, FlowTrigger::Back, Screen::Network},
    {Screen::Address, FlowTrigger::Connect, Screen::Connecting},
    {Screen::Connecting, FlowTrigger::Back, Screen::Network},
    {Screen::Connecting, FlowTrigger::Enter, Screen::Lobby},
    {Screen::Connecting, FlowTrigger::Fail, Screen::Problem},
    {Screen::Lobby, FlowTrigger::Fail, Screen::Problem},
    {Screen::Playing, FlowTrigger::Fail, Screen::Problem},
    {Screen::Paused, FlowTrigger::Fail, Screen::Problem},
    {Screen::PauseOptions, FlowTrigger::Fail, Screen::Problem},
    {Screen::Results, FlowTrigger::Fail, Screen::Problem},
    {Screen::Problem, FlowTrigger::Back, Screen::Network},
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

constexpr std::array kTitle{Item::Play, Item::Network, Item::Options, Item::Quit};
constexpr std::array kOnlyBack{Item::Back};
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
    case Screen::Connecting:
    case Screen::Problem:
        return kOnlyBack;
    case Screen::Network: // has as many as there are games
    case Screen::Address: // is a number to change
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

// "192.168.0.10" as 192168000010; zeros for what is not an address.
std::array<uint8_t, 12> digits_of(std::string_view address) {
    std::array<uint8_t, 12> digits{};
    size_t number = 0;
    uint32_t value = 0;
    const auto put = [&] {
        if (number < 4 && value <= 255) {
            digits.at(number * 3) = static_cast<uint8_t>(value / 100);
            digits.at(number * 3 + 1) = static_cast<uint8_t>(value / 10 % 10);
            digits.at(number * 3 + 2) = static_cast<uint8_t>(value % 10);
        }
        ++number;
        value = 0;
    };
    for (const char c : address) {
        if (c == '.') {
            put();
        } else if (c >= '0' && c <= '9' && value <= 255) {
            value = value * 10 + static_cast<uint32_t>(c - '0');
        } else {
            return {};
        }
    }
    put();
    return digits;
}

std::string address_of(const std::array<uint8_t, 12>& digits) {
    const auto number = [&](size_t i) {
        return digits.at(i) * 100 + digits.at(i + 1) * 10 + digits.at(i + 2);
    };
    return std::format("{}.{}.{}.{}", number(0), number(3), number(6), number(9));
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
    , settings_(std::move(settings))
    , saved_(settings_) {}

std::span<const Item> Flow::items() const {
    if (screen_ == Screen::Network) {
        return network_items_;
    }
    if (network_.side == Side::Guest && screen_ == Screen::Lobby) {
        return kOnlyBack; // when it starts is for the host to say
    }
    return screen_ == Screen::Results && network_.side == Side::Guest ? kGuestResults : items_of(screen_);
}

Item Flow::item() const {
    const std::span<const Item> all = items();
    return all.empty() ? Item::None : all[selected_];
}

const Network::Game* Flow::chosen_game() const {
    return item() == Item::Game ? &network_.games.at(selected_ - 1) : nullptr; // after Create
}

void Flow::set_network(const Network& network) {
    // The list changes under who is choosing, and the chosen one must stay the same.
    const size_t games = network_.games.size();
    if (screen_ == Screen::Network) {
        if (const Network::Game* chosen = chosen_game()) {
            const auto still = std::ranges::find_if(network.games, [&](const Network::Game& game) {
                return game.address == chosen->address && game.port == chosen->port;
            });
            selected_ =
                still == network.games.end() ? 0 : static_cast<size_t>(still - network.games.begin()) + 1;
        } else if (selected_ > games) {
            selected_ = selected_ - games + network.games.size();
        }
    }
    network_ = network;
    network_items_.assign(1, Item::Create);
    network_items_.insert(network_items_.end(), network_.games.size(), Item::Game);
    network_items_.insert(network_items_.end(), {Item::Address, Item::Back});
}

uint32_t Flow::slots_here() const {
    return ((1u << kMaxLocalPlayers) - 1u) & ~network_.elsewhere;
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
        const std::span<const Item> all = items(); // back to the line of the options
        selected_ = static_cast<size_t>(std::ranges::find(all, Item::Options) - all.begin()) %
                    std::max<size_t>(all.size(), 1);
        outcome.settings_changed = settings_ != saved_;
        saved_ = settings_;
    }
    const bool was_online = network_.side != Side::Alone;
    if (screen_ == Screen::Title && before != Screen::TitleOptions) {
        players.clear();
        lost_ = 0;
        // Before the match, only guests changed the World, and who follows one.
        outcome.new_session = was_online || (before != Screen::Lobby && before != Screen::Network);
        outcome.leave_network = was_online;
    }
    if (trigger == FlowTrigger::Fail || (before == Screen::Connecting && screen_ == Screen::Network)) {
        outcome.new_session = was_online;
        outcome.leave_network = true;
    }
    if (screen_ == Screen::Network) {
        bots_ = 0;
        players.move_to((1u << players.players().size()) - 1u);
    }
    if (before == Screen::Lobby && screen_ == Screen::Playing && network_.side != Side::Guest) {
        outcome.new_session = true; // so that the replay has only the match
    }
    again_ = trigger == FlowTrigger::Again;
}

bool Flow::may_use(uint32_t device, const LocalPlayers& players) const {
    const bool joined = player_with(players, device) != nullptr;
    switch (screen_) {
    case Screen::Title:
    case Screen::TitleOptions:
    case Screen::Problem:
        return true;
    case Screen::Network:
    case Screen::Address:
    case Screen::Connecting:
    case Screen::Lobby:
        return joined || players.players().empty();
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
    case Item::Network:
        go(FlowTrigger::Network, outcome, players);
        players.join(press.device);
        break;
    case Item::Create:
        go(FlowTrigger::Join, outcome, players);
        outcome.host = true;
        break;
    case Item::Game:
        connect(*chosen_game(), outcome, players);
        break;
    case Item::Address: {
        go(FlowTrigger::Address, outcome, players);
        const std::string& known = settings_.address.empty() ? network_.address : settings_.address;
        digits_ = digits_of(known);
        digit_ = settings_.address.empty() ? 9 : 0; // others of the network differ in the last number
        break;
    }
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

void Flow::connect(const Network::Game& game, Outcome& outcome, LocalPlayers& players) {
    outcome.join = game; // a copy, before the list changes
    go(FlowTrigger::Connect, outcome, players);
}

void Flow::set_digit(int32_t value) {
    digits_.at(digit_) = static_cast<uint8_t>((value + 10) % 10);
    const auto number = std::span(digits_).subspan(digit_ / 3 * 3, 3);
    if (number[0] * 100 + number[1] * 10 + number[2] > 255) {
        std::ranges::copy(std::array<uint8_t, 3>{2, 5, 5}, number.begin());
    }
}

void Flow::type_address(const nr::input::Keyboard& keyboard) {
    using nr::input::Key;
    for (int32_t digit = 0; digit < 10; ++digit) {
        if (keyboard.pressed.test(static_cast<size_t>(Key::Digit0) + static_cast<size_t>(digit))) {
            set_digit(digit);
            digit_ = std::min(digit_ + 1, digits_.size() - 1);
        }
    }
}

void Flow::edit_address(const MenuPress& press, bool erases, Outcome& outcome, LocalPlayers& players) {
    if (erases && digit_ > 0) {
        --digit_;
    } else if (press.back) {
        go(FlowTrigger::Back, outcome, players);
    } else if (press.accept || press.pause) {
        settings_.address = address_of(digits_);
        outcome.settings_changed = settings_ != saved_;
        saved_ = settings_;
        connect({.name = {}, .address = settings_.address}, outcome, players);
    } else if (press.up != press.down) {
        set_digit(digits_.at(digit_) + (press.up ? 1 : -1));
    } else if (press.left != press.right) {
        digit_ = (digit_ + (press.right ? 1 : digits_.size() - 1)) % digits_.size();
    }
}

// What happens without anybody here pressing anything.
void Flow::follow_network(const nr::World& world, Outcome& outcome, LocalPlayers& players) {
    if (!network_.problem.empty()) {
        problem_ = network_.problem;
        go(FlowTrigger::Fail, outcome, players);
        return;
    }
    if (network_.side != Side::Guest || !network_.in_game) {
        return;
    }
    if (screen_ == Screen::Connecting) {
        players.move_to(slots_here());
        go(FlowTrigger::Enter, outcome, players);
    }
    const Match* match = find_match(world);
    if (screen_ == Screen::Lobby && (match == nullptr || match->state != MatchState::Waiting)) {
        go(FlowTrigger::Start, outcome, players);
    }
    if (screen_ == Screen::Results && match != nullptr && match->state != MatchState::Finished) {
        go(FlowTrigger::Again, outcome, players); // who hosts started another one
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
    follow_network(world, outcome, players);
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
        const bool gathers = screen_ == Screen::Lobby || screen_ == Screen::Network;
        if (gathers && player == nullptr && (press.joins || press.back)) {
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
        if (screen_ == Screen::Address) {
            // It is also a key to go back, and in the middle of a text it means something else.
            const bool erases = press.device == 0 &&
                                devices.keyboard.pressed.test(static_cast<size_t>(nr::input::Key::Backspace));
            edit_address(press, erases, outcome, players);
            continue;
        }
        const size_t count = items().size();
        if (press.back) {
            go(screen_ == Screen::Paused ? FlowTrigger::Resume : FlowTrigger::Back, outcome, players);
        } else if (press.pause) {
            if (screen_ == Screen::Paused) {
                go(FlowTrigger::Resume, outcome, players);
            } else if (network_.side != Side::Guest) { // for whom the host starts
                go(FlowTrigger::Start, outcome, players);
            }
        } else if (press.accept) {
            choose(press, outcome, players);
        } else if (press.up != press.down) {
            selected_ = (selected_ + (press.down ? 1 : count - 1)) % count;
        } else if (press.left != press.right) {
            adjust(press.right ? 1 : -1, players);
        }
    }
    if (screen_ == Screen::Address && before == Screen::Address) {
        type_address(devices.keyboard);
    }
    players.set_open(slots_here() & ~bot_slots(players));
    const bool playing = screen_ == Screen::Playing;
    Joining joining = Joining::Nobody;
    if (playing || screen_ == Screen::Lobby || screen_ == Screen::Network) {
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
    // Over the network, who waits and who paused are there, standing still.
    const bool waits = screen_ == Screen::Lobby;
    const bool goes_on = (paused() || waits) && network_.side != Side::Alone;
    if (screen_ != Screen::Playing && screen_ != Screen::Results && !goes_on) {
        return;
    }
    const std::span<const nr::SlotCommand> people = players.commands();
    out.assign(people.begin(), people.end());
    for (uint32_t left = bot_slots(players); left != 0; left &= left - 1) {
        const auto slot = static_cast<uint8_t>(std::countr_zero(left));
        out.push_back({slot, waits ? nr::PlayerCommand{} : brains_.command(world, slot, false)});
    }
    if (out.empty() || waits) {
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
    if (network_.side != Side::Guest && (enough || again_) &&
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
        } else if (((network_.elsewhere & world.players.active) >> slot & 1u) != 0) {
            who = "network";
        } else if (((bots >> slot) & 1u) != 0) {
            who = "bot";
        }
        Value player = Value::object();
        player.add("number", Value::from_int(slot + 1));
        player.add("color", Value::from_string(color_of(world, slot)));
        player.add("who", Value::from_string(std::move(who)));
        list.push(std::move(player));
    }
    data.add("side", Value::from_string(name_of(network_.side)));
    data.add("people", Value::from_int(static_cast<int64_t>(people.size())));
    data.add("address", Value::from_string(network_.address));
    data.add("problem", Value::from_string(problem_));
    Value& games = data.add("games", Value::array());
    for (const Network::Game& game : network_.games) {
        Value one = Value::object();
        one.add("name", Value::from_string(game.name));
        one.add("players", Value::from_int(game.players));
        one.add("room", Value::from_int(game.room));
        one.add("chosen", Value::from_bool(&game == chosen_game()));
        games.push(std::move(one));
    }
    Value& digits = data.add("digits", Value::array());
    for (size_t i = 0; i < digits_.size(); ++i) {
        Value one = Value::object();
        one.add("digit", Value::from_int(digits_.at(i)));
        one.add("chosen", Value::from_bool(i == digit_));
        one.add("dot", Value::from_bool(i % 3 == 2 && i + 1 < digits_.size()));
        digits.push(std::move(one));
    }
    return data;
}

} // namespace game
