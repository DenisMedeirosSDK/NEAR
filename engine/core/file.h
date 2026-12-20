#pragma once

#include "core/error.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nr {

// Paths are UTF-8 everywhere in the engine. On Windows, std::filesystem::path(std::string) uses the ANSI code page
// and breaks names with accents, so always convert with these two.
std::filesystem::path path_from_utf8(std::string_view utf8);
std::string path_to_utf8(const std::filesystem::path& path);

Result<std::string> read_text(const std::filesystem::path& path);
Result<std::vector<std::byte>> read_bytes(const std::filesystem::path& path);

// Writes to a temporary file and renames it over the target, so a reader (editor, hot reload, another agent) never
// sees half a file. Creates missing folders.
Result<void> write_atomic(const std::filesystem::path& path, std::span<const std::byte> bytes);
Result<void> write_text_atomic(const std::filesystem::path& path, std::string_view text);

} // namespace nr
