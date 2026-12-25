#pragma once

#include "core/error.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nr {

// Paths are UTF-8 everywhere in the engine. On Windows, std::filesystem::path(std::string) uses the ANSI code
// page and breaks names with accents, so always convert with these two.
std::filesystem::path path_from_utf8(std::string_view utf8);
std::string path_to_utf8(const std::filesystem::path& path);

Result<std::string> read_text(const std::filesystem::path& path);
Result<std::vector<std::byte>> read_bytes(const std::filesystem::path& path);

// Writes to a temporary file and renames it over the target, so a reader (editor, hot reload, another agent)
// never sees half a file. Creates missing folders.
Result<void> write_atomic(const std::filesystem::path& path, std::span<const std::byte> bytes);
Result<void> write_text_atomic(const std::filesystem::path& path, std::string_view text);

// Folder of the running program, or empty if the system does not say.
std::filesystem::path program_folder();

// The closest folder to `from`, itself included, that has `what` inside, or empty.
std::filesystem::path find_upwards(std::filesystem::path from, const std::filesystem::path& what);

// The programs look for assets/ and .near/ in the current folder, which is the project when near opens them.
// Opened from somewhere else, such as Visual Studio or a double click, they go to the project they are in, if
// any. For the start of main(): the current folder belongs to the whole process.
void enter_project_folder();

} // namespace nr
