#include "editor/play.h"

#include "core/file.h"
#include "core/hash.h"

#include <format>
#include <system_error>

namespace nr::editor {

Result<void> Play::start(const Document& document, int bots) {
    stop();
    std::filesystem::path scene = document.file();
    if (document.changed()) {
        // One file for each text, so that a report of this match can be replayed after others.
        const std::string stem = path_to_utf8(scene.stem());
        scene = settings_.drafts /
                path_from_utf8(std::format("{}-{:016x}.json", stem, hash_string(document.text())));
        std::error_code failed;
        std::filesystem::create_directories(settings_.drafts, failed);
        if (failed) {
            return fail("{}: {}", path_to_utf8(settings_.drafts), failed.message());
        }
        if (Result<void> written = write_text_atomic(scene, document.text()); !written) {
            return written;
        }
    }
    std::vector<std::string> arguments{"--scene", path_to_utf8(scene), "--play", "--bots",
                                       std::to_string(bots)};
    arguments.append_range(settings_.arguments);
    Result<platform::Program> game = platform::Program::start(settings_.game, arguments);
    if (!game) {
        return std::unexpected(std::move(game).error());
    }
    game_ = std::move(*game);
    return {};
}

std::optional<int> Play::ended() {
    const std::optional<int> code = game_ ? game_->ended() : std::nullopt;
    if (code) {
        stop();
    }
    return code;
}

} // namespace nr::editor
