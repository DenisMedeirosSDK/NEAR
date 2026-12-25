#include "game/input/players.h"

#include "core/log.h"
#include "game/input/menu.h"
#include "game/sim/buttons.h"

#include <algorithm>
#include <bitset>
#include <cmath>

namespace game {

namespace {

constexpr uint32_t kKeyboard = 0;
constexpr float kMaxPitch = 1.5f; // just short of straight up, where the camera would flip

template <class Control, size_t N>
bool any(const std::vector<Control>& controls, const std::bitset<N>& state) {
    return std::ranges::any_of(controls,
                               [&](Control control) { return state.test(static_cast<size_t>(control)); });
}

template <class Map, size_t N>
uint32_t actions(const Map& map, const std::bitset<N>& state) {
    return (any(map.jump, state) ? kJump : 0u) | (any(map.push, state) ? kPush : 0u) |
           (any(map.run, state) ? kRun : 0u);
}

// The keys only, when the pointer belongs to a tool window.
nr::input::Keyboard without_mouse(nr::input::Keyboard keyboard, bool mouse_busy) {
    using nr::input::Key;
    if (mouse_busy) {
        for (const Key key : {Key::MouseLeft, Key::MouseRight, Key::MouseMiddle}) {
            keyboard.held.reset(static_cast<size_t>(key));
            keyboard.pressed.reset(static_cast<size_t>(key));
        }
        keyboard.mouse_motion = nr::Vec2(0.f);
    }
    return keyboard;
}

} // namespace

LocalPlayers::Intent LocalPlayers::read(const nr::input::Keyboard& keyboard, bool mouse_busy) const {
    using nr::input::Key;
    const KeyboardControls& map = controls_.keyboard;
    const auto [held, pressed, motion] = without_mouse(keyboard, mouse_busy);
    const auto axis = [&](const std::vector<Key>& plus, const std::vector<Key>& minus) {
        return (any(plus, held) ? 1.f : 0.f) - (any(minus, held) ? 1.f : 0.f);
    };
    Intent intent;
    // Two keys at once must not walk faster than one.
    intent.move = nr::input::apply_dead_zone({axis(map.right, map.left), axis(map.forward, map.back)}, 0.f);
    intent.turn = -motion * nr::deg_to_rad(map.look_deg_per_pixel);
    intent.held = actions(map, held);
    intent.pressed = actions(map, pressed);
    return intent;
}

LocalPlayers::Intent LocalPlayers::read(const nr::input::Gamepad& gamepad, float seconds) const {
    const GamepadControls& map = controls_.gamepad;
    const auto stick = [&](nr::input::Stick which) {
        return nr::input::apply_dead_zone(
            which == nr::input::Stick::Left ? gamepad.left_stick : gamepad.right_stick, map.dead_zone);
    };
    const nr::Vec2 look = stick(map.look);
    Intent intent;
    intent.move = stick(map.move);
    intent.turn = nr::Vec2(-look.x, look.y) * nr::deg_to_rad(map.look_deg_per_second) * seconds;
    intent.held = actions(map, gamepad.held);
    intent.pressed = actions(map, gamepad.pressed);
    return intent;
}

std::optional<LocalPlayers::Intent> LocalPlayers::read(uint32_t device, const nr::input::Devices& devices,
                                                       float seconds, bool mouse_busy) const {
    if (device == kKeyboard) {
        return read(devices.keyboard, mouse_busy);
    }
    const nr::input::Gamepad* gamepad = devices.find(device);
    return gamepad != nullptr ? std::optional(read(*gamepad, seconds)) : std::nullopt;
}

void LocalPlayers::update(const nr::input::Devices& devices, float seconds, const Reading& reading) {
    for (LocalPlayer& player : players_) {
        if (!player.device) {
            continue;
        }
        Buttons& buttons = buttons_[player.slot];
        const std::optional<Intent> intent = read(*player.device, devices, seconds, reading.mouse_busy);
        if (!intent) {
            nr::log::info("input", "player {} lost the gamepad; any free device can press a button to go on",
                          player.slot + 1);
            player.device.reset();
            buttons = {};
            continue;
        }
        if (!reading.playing) {
            buttons = {.ignored = intent->held};
            continue;
        }
        player.yaw = std::remainder(player.yaw + intent->turn.x, 2.f * nr::kPi);
        player.pitch = std::clamp(player.pitch + intent->turn.y, -kMaxPitch, kMaxPitch);
        buttons.move = intent->move;
        buttons.ignored &= intent->held;
        buttons.held = intent->held & ~buttons.ignored;
        buttons.pending |= intent->pressed;
    }
    if (reading.joining == Joining::Nobody) {
        return;
    }
    const bool returning = reading.joining == Joining::Returning;
    // Still down from the press that joined, the buttons do nothing until they are up.
    if (joins(controls_, without_mouse(devices.keyboard, reading.mouse_busy))) {
        if (const LocalPlayer* player = take_slot(kKeyboard, returning)) {
            buttons_[player->slot] = {.ignored = read(devices.keyboard, reading.mouse_busy).held};
        }
    }
    for (const nr::input::Gamepad& gamepad : devices.gamepads) {
        if (joins(controls_, gamepad)) {
            if (const LocalPlayer* player = take_slot(gamepad.id, returning)) {
                buttons_[player->slot] = {.ignored = read(gamepad, seconds).held};
            }
        }
    }
}

void LocalPlayers::join(uint32_t device) {
    take_slot(device, false);
}

void LocalPlayers::clear() {
    players_.clear();
    buttons_ = {};
}

const LocalPlayer* LocalPlayers::take_slot(uint32_t device, bool returning) {
    if (std::ranges::contains(players_, std::optional(device), &LocalPlayer::device)) {
        return nullptr;
    }
    auto player = std::ranges::find(players_, std::optional<uint32_t>(), &LocalPlayer::device);
    if (player == players_.end()) {
        if (returning || players_.size() >= max_players_) {
            return nullptr;
        }
        // Nobody leaves alone, so the next slot is always free.
        players_.push_back({.slot = static_cast<uint8_t>(players_.size())});
        player = players_.end() - 1;
    }
    player->device = device;
    buttons_[player->slot] = {};
    nr::log::info("input", "player {} plays with {}", player->slot + 1,
                  device == kKeyboard ? "keyboard and mouse" : "a gamepad");
    return &*player;
}

void LocalPlayers::look(uint8_t slot, float yaw) {
    const auto player = std::ranges::find(players_, slot, &LocalPlayer::slot);
    if (player != players_.end()) {
        player->yaw = yaw;
        player->pitch = kStartPitch;
    }
}

std::span<const nr::SlotCommand> LocalPlayers::commands() {
    commands_.clear();
    for (const LocalPlayer& player : players_) {
        Buttons& buttons = buttons_[player.slot];
        commands_.push_back({player.slot, nr::quantize({.move = buttons.move,
                                                        .yaw = player.yaw,
                                                        .pitch = player.pitch,
                                                        .buttons = buttons.held | buttons.pending})});
        buttons.pending = 0;
    }
    return commands_;
}

bool LocalPlayers::uses_mouse() const {
    return std::ranges::contains(players_, std::optional(kKeyboard), &LocalPlayer::device);
}

} // namespace game
