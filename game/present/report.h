#pragma once

// A folder with what is needed to see a problem again (docs/FERRAMENTAL.md, section 4): made with F8 while
// playing, and by crashes.
//
//   input.replay    every command since the start: near replay <folder> --verify. Only who hosts has it
//   start.state     where the replay starts from, only when the game itself started from a state
//   now.state       the state at the moment: near run --load-state <folder>
//   state.json      the same, to read
//   screenshot.png  what was on the screen
//   log.jsonl       the last messages
//   crash.txt       what happened and the call stack
//   info.json       version, machine, scene and players

#include "assets/picture.h"
#include "core/error.h"
#include "data/json.h"
#include "sim/replay.h"
#include "sim/world.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>

namespace game {

struct Report {
    const nr::Replay* replay = nullptr;           // null in somebody else's game: the commands are not here
    std::span<const std::byte> start_state;       // with replay->state
    const nr::World* world = nullptr;             // null in a crash, when it may be in the middle of a tick
    const nr::assets::Picture* picture = nullptr; // may be null
    std::string crash;                            // empty when nothing crashed
    nr::json::Value info = nr::json::Value::object(); // more for info.json
};

inline constexpr const char* kStartState = "start.state";

// Writes the folder, named after the date and time, inside `reports`. Returns it.
nr::Result<std::filesystem::path> write_report(const std::filesystem::path& reports, const Report& report);

} // namespace game
