#include "game/present/changes.h"

#include "core/file.h"
#include "core/log.h"

#include <array>
#include <string_view>
#include <system_error>
#include <utility>

namespace game {

std::vector<Change> Changes::poll() {
    std::error_code none;
    const uintmax_t size = std::filesystem::file_size(file_, none);
    if (none || size <= read_) {
        return {};
    }
    const nr::Result<std::string> text = nr::read_text(file_);
    if (!text || text->size() <= read_) {
        return {};
    }
    std::string_view added = std::string_view(*text).substr(static_cast<size_t>(read_));
    std::vector<Change> changes;
    // The last line may be half written.
    for (size_t end = added.find('\n'); end != std::string_view::npos; end = added.find('\n')) {
        const std::string_view line = added.substr(0, end);
        added.remove_prefix(end + 1);
        read_ += end + 1;
        const size_t space = line.find(' ');
        const std::string_view word = line.substr(0, space);
        const std::string_view rest = space == std::string_view::npos ? "" : line.substr(space + 1);
        constexpr std::array kWords{std::pair{std::string_view("changed"), Change::Kind::Asset},
                                    std::pair{std::string_view("shader"), Change::Kind::Shader},
                                    std::pair{std::string_view("clear"), Change::Kind::Clear},
                                    std::pair{std::string_view("problem"), Change::Kind::Problem}};
        bool known = false;
        for (const auto& [name, kind] : kWords) {
            if (word == name) {
                changes.push_back({.kind = kind, .what = std::string(rest)});
                known = true;
            }
        }
        if (!known) {
            nr::log::warn("reload", "unknown line in {}: '{}'", nr::path_to_utf8(file_), line);
        }
    }
    return changes;
}

} // namespace game
