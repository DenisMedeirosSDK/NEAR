#pragma once

#include "core/jobs.h"
#include "game/sim/bot.h"
#include "sim/assets.h"
#include "sim/input.h"
#include "sim/world.h"

#include <cstdint>
#include <span>
#include <vector>

// A computer with the game open, for the tests that need more than one.
struct Machine {
    nr::JobSystem jobs{1};
    nr::Assets assets;
    nr::World world;
    game::Bots bots;
    std::vector<nr::SlotCommand> commands;

    Machine();

    void load_arena();
    void tick(std::span<const nr::SlotCommand> of_all);
    // A tick with bots in the first slots.
    void play(uint8_t players);
    uint64_t hash() const;
};
