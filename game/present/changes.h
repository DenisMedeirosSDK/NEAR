#pragma once

// What `near run` says about the files that change while the game is open. It watches them, cooks and
// compiles, and adds a line to a file, because the game has neither the importers nor the compiler
// (tools/nearlib/watch.py):
//
//   changed materials/gold.json   an asset, ready to be read again
//   shader scene                  compiled to scene.spv, next to this file
//   clear                         the problems told before are gone, and the ones left follow
//   problem <text>                what could not be cooked or compiled

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace game {

struct Change {
    enum class Kind : uint8_t { Asset, Shader, Clear, Problem };

    Kind kind = Kind::Asset;
    std::string what;
};

class Changes {
public:
    explicit Changes(std::filesystem::path file)
        : file_(std::move(file)) {}

    // The lines added since the last call. Costs one look at the size of the file when there are none.
    std::vector<Change> poll();

private:
    std::filesystem::path file_;
    uintmax_t read_ = 0;
};

} // namespace game
