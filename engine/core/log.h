#pragma once

#include <filesystem>
#include <format>
#include <string_view>
#include <utility>

namespace nr::log {

enum class Level { Debug, Info, Warn, Error };

struct Options {
    Level console_level = Level::Info;
    // One JSON object per line with every message, whatever the console level. Empty disables it.
    std::filesystem::path jsonl_path;
};

// Output is written by a background thread. Before init and after shutdown, messages go straight to stderr.
void init(const Options& options = {});
// Writes everything still queued. Safe to call more than once.
void shutdown();

void write(Level level, std::string_view module, std::string_view message);

template <class... Args>
void debug(std::string_view module, std::format_string<Args...> format, Args&&... args) {
    write(Level::Debug, module, std::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void info(std::string_view module, std::format_string<Args...> format, Args&&... args) {
    write(Level::Info, module, std::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void warn(std::string_view module, std::format_string<Args...> format, Args&&... args) {
    write(Level::Warn, module, std::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void error(std::string_view module, std::format_string<Args...> format, Args&&... args) {
    write(Level::Error, module, std::format(format, std::forward<Args>(args)...));
}

} // namespace nr::log
