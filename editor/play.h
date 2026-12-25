#pragma once

// The game, opened on the scene as it is in the editor. It is another process: closing it, or a crash of it,
// changes nothing here.

#include "core/error.h"
#include "editor/document.h"
#include "platform/program.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace nr::editor {

struct PlaySettings {
    std::filesystem::path game;         // near_game; empty when there is none to open
    std::filesystem::path drafts;       // where scenes that were not saved are written for it
    std::vector<std::string> arguments; // besides the scene and the bots
};

class Play {
public:
    explicit Play(PlaySettings settings)
        : settings_(std::move(settings)) {}

    bool possible() const { return !settings_.game.empty(); }

    bool running() const { return game_.has_value(); }

    // From the start of the match, in place of the game that was open.
    Result<void> start(const Document& document, int bots);

    void stop() { game_.reset(); }

    // Its exit code, once, when it ends by itself.
    std::optional<int> ended();

private:
    PlaySettings settings_;
    std::optional<platform::Program> game_;
};

} // namespace nr::editor
