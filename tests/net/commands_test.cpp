#include "game/sim/tick.h"
#include "net/client.h"
#include "net/command_queue.h"
#include "net/host.h"
#include "net/loopback.h"
#include "sim/input.h"
#include "sim/recorder.h"
#include "sim/replay.h"
#include "support/machine.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <ostream> // doctest prints std::string_view with operator<<
#include <span>
#include <vector>

using namespace nr;
using net::Client;
using net::CommandQueue;
using net::Host;
using net::Loopback;

namespace {

constexpr double kStep = 1.0 / 60.0;

PlayerCommand walking(int8_t speed, uint32_t buttons = 0) {
    return {.move_y = speed, .yaw = 100, .buttons = buttons};
}

void push(CommandQueue& queue, uint32_t tick, const PlayerCommand& command) {
    queue.push(tick, {&command, 1});
}

const PlayerCommand* of_slot(std::span<const SlotCommand> commands, uint8_t slot) {
    const auto found = std::ranges::find(commands, slot, &SlotCommand::slot);
    return found == commands.end() ? nullptr : &found->command;
}

} // namespace

TEST_CASE("net: commands wait a little, and then come one per tick, in order") {
    CommandQueue queue(1);
    push(queue, 2, walking(2));
    CHECK(queue.next()[0].move_y == 0); // nothing yet: there would be nothing to spare
    push(queue, 1, walking(1));
    push(queue, 1, walking(99)); // the same tick again
    push(queue, 3, walking(3));
    for (int8_t i = 1; i <= 3; ++i) {
        CHECK(queue.next()[0].move_y == i);
        CHECK(queue.taken() == static_cast<uint32_t>(i));
    }
    push(queue, 2, walking(99)); // too late
    CHECK(queue.waiting() == 0);
    CHECK(queue.missed() == 0);
}

TEST_CASE("net: without commands the last one goes on, and then the player stands still") {
    CommandQueue queue(1);
    for (uint32_t tick = 1; tick <= 3; ++tick) {
        push(queue, tick, walking(50, 1));
    }
    for (int i = 0; i < 3 + CommandQueue::kTicksToRepeat; ++i) {
        CHECK(queue.next()[0].move_y == 50);
    }
    CHECK(queue.next()[0].move_y == 0);
    CHECK(queue.next()[0].buttons == 0);
    CHECK(queue.next()[0].yaw == 100); // still looking the same way
    CHECK(queue.taken() == 3);
    CHECK(queue.missed() == CommandQueue::kTicksToRepeat + 3);
    push(queue, 4, walking(60));
    CHECK(queue.next()[0].move_y == 60);
}

TEST_CASE("net: a queue that got long shrinks without losing a button") {
    CommandQueue queue(1);
    uint32_t sent = 0;
    int pressed = 0;
    for (int i = 0; i < 20; ++i) {
        ++sent;
        push(queue, sent, walking(1));
    }
    uint32_t before = 0;
    for (int i = 0; i < 60 * 25; ++i) {
        ++sent;
        push(queue, sent, walking(1, sent % 7 == 0 ? 1u : 0u)); // down for one tick only
        const uint32_t buttons = queue.next()[0].buttons;
        pressed += buttons != 0 && before == 0 ? 1 : 0;
        before = buttons;
    }
    CHECK(queue.waiting() <= CommandQueue::kSpare + 1);
    CHECK(queue.missed() == 0);
    CHECK(pressed >= static_cast<int>(queue.taken() / 7) - 2);
}

TEST_CASE("net: the players of a client play on the host through a bad network") {
    Loopback network({.delay_s = 0.05, .jitter_s = 0.02, .loss = 0.05f});
    Machine here;
    here.load_arena();
    Machine there;
    Host host(network.host(), {.data = 1, .buttons = 0b111});
    Client client(network.join(), {.data = 1, .players = 2});
    Recorder recorder({.scene = "arena.json"});
    std::vector<SlotCommand> commands;
    uint64_t sent = 0;
    int pressed_there = 0;
    int pressed_here = 0;
    constexpr uint64_t kTicks = 1800;
    for (uint64_t tick = 0; tick < kTicks; ++tick) {
        const double now = static_cast<double>(tick) * kStep;
        client.update(now, there.world);
        if (client.joined()) {
            ++sent;
            const std::vector<PlayerCommand> wanted{scripted_command(2, sent), scripted_command(3, sent)};
            pressed_there +=
                (wanted[0].buttons & 1u) != 0 && (scripted_command(2, sent - 1).buttons & 1u) == 0 ? 1 : 0;
            client.send(wanted);
        }
        host.update(now, here.world, 0b1100);
        commands = {{0, scripted_command(0, tick)}};
        host.commands(commands);
        recorder.before_tick(here.world, commands);
        here.tick(commands);
        recorder.after_tick(here.world);
        pressed_here += here.world.players.pressed(2, 1u) ? 1 : 0;
        if (const PlayerCommand* command = of_slot(commands, 2); command != nullptr && tick > 60) {
            // Exactly what was asked, in the tick it was asked for.
            const uint32_t taken = host.guests()[0].commands.taken();
            CHECK(command->yaw == scripted_command(2, taken).yaw);
        }
    }
    REQUIRE(client.joined());
    REQUIRE(host.guests().size() == 1);
    const CommandQueue& queue = host.guests()[0].commands;
    MESSAGE("missed ", queue.missed(), " of ", kTicks, " ticks, ", queue.waiting(), " waiting");
    CHECK(queue.missed() <= kTicks / 100);
    CHECK(sent - queue.taken() < 12); // a tenth of a second is the way itself
    CHECK(pressed_here >= pressed_there - 1);
    CHECK(here.world.players.active == 0b1101);

    // The recording has everybody's commands, so it plays without any network.
    Machine again;
    again.load_arena();
    const std::optional<Divergence> divergence = play_replay(
        again.world, [](World& world, std::span<const SlotCommand> of_all) { game::tick(world, of_all); },
        recorder.replay(), kTicks, true);
    CHECK_MESSAGE(!divergence, (divergence ? divergence->describe() : ""));
    CHECK(again.hash() == here.hash());
}

TEST_CASE("net: a player who is gone stands still, and the next one to join takes the place") {
    Loopback network({.timeout_s = 0.5});
    Machine here;
    here.load_arena();
    Machine there;
    Host host(network.host(), {.data = 1});
    auto client = std::make_unique<Client>(network.join(), Client::Desc{.data = 1, .players = 1});
    std::vector<SlotCommand> commands;
    double now = 0.0;
    const auto run = [&](int ticks, uint32_t open) {
        for (int i = 0; i < ticks; ++i) {
            now += kStep;
            if (client) {
                client->update(now, there.world);
                if (client->joined()) {
                    const PlayerCommand forward = walking(127);
                    client->send({&forward, 1});
                }
            }
            host.update(now, here.world, open);
            commands.clear();
            host.commands(commands);
            here.tick(commands);
        }
    };
    run(20, 0b1010);
    REQUIRE(of_slot(commands, 1) != nullptr);
    CHECK(of_slot(commands, 1)->move_y == 127);
    client.reset();
    run(60, 0b1010);
    CHECK(host.guests().empty());
    CHECK(host.vacant() == 0b0010);
    REQUIRE(of_slot(commands, 1) != nullptr); // still in the game
    CHECK(of_slot(commands, 1)->move_y == 0);
    CHECK(of_slot(commands, 1)->yaw == 100);

    SUBCASE("someone joins") {
        client = std::make_unique<Client>(network.join(), Client::Desc{.data = 1, .players = 1});
        run(20, 0b1011); // slot 0 is free too, and comes first otherwise
        CHECK(client->slots() == 0b0010);
        CHECK(host.vacant() == 0);
        CHECK(commands.size() == 1);
    }
    SUBCASE("someone on the host takes it") {
        run(1, 0b1000);
        CHECK(host.vacant() == 0);
        CHECK(commands.empty());
    }
    SUBCASE("another match begins") {
        host.send_state(here.world);
        CHECK(host.vacant() == 0);
    }
}

TEST_CASE("net: a guest presses only the buttons it may") {
    Loopback network({});
    Machine here;
    Machine there;
    Host host(network.host(), {.data = 1, .buttons = 0b011});
    Client client(network.join(), {.data = 1, .players = 1});
    std::vector<SlotCommand> commands;
    for (int i = 0; i < 20; ++i) {
        client.update(i * kStep, there.world);
        if (client.joined()) {
            const PlayerCommand all{.move_x = -128, .move_y = -128, .buttons = ~0u};
            client.send({&all, 1});
        }
        host.update(i * kStep, here.world, 1);
        commands.clear();
        host.commands(commands);
    }
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].command.buttons == 0b011);
    CHECK(commands[0].command.move_x == -127);
    CHECK(commands[0].command.move_y == -127);
}
