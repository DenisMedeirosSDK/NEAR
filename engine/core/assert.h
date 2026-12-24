#pragma once

#include <format>
#include <functional>
#include <source_location>
#include <string>

// NR_ASSERT(condition, "format {}", args...) checks for bugs: things that can only happen if the code is
// wrong. Expected failures, such as a missing file, use nr::Result instead.
//
// On failure it logs the condition, the message and the call stack, then ends the process with
// kAssertExitCode, without opening any dialog. Compiled out of the ship preset, so the condition must not
// have side effects.

namespace nr {

constexpr int kAssertExitCode = 134;
constexpr int kCrashExitCode = 139;

[[noreturn]] void assert_failed(const char* condition, const std::string& message,
                                std::source_location where = std::source_location::current());

// Call first thing in main: a crash (invalid access, uncaught exception) writes what happened and the call
// stack to the log and ends the process with kCrashExitCode, instead of waiting for someone to click a
// dialog. Under a sanitizer, invalid accesses stay with it.
void handle_crashes();

// Runs when a crash or a failed assert is about to end the process, with what was logged about it: the last
// chance to save what helps to reproduce it. It may run on any thread, once, and a crash inside it just ends
// the process. Empty removes it.
void on_crash(std::function<void(const std::string& what)> handler);

} // namespace nr

#if NR_ASSERTS
#define NR_ASSERT(condition, ...)                                                                            \
    do {                                                                                                     \
        if (!(condition)) [[unlikely]] {                                                                     \
            ::nr::assert_failed(#condition, ::std::format(__VA_ARGS__));                                     \
        }                                                                                                    \
    } while (false)
#else
// Unevaluated, but the condition and the arguments still count as used, so ship builds have no unused
// warnings.
#define NR_ASSERT(condition, ...)                                                                            \
    static_cast<void>(sizeof(!(condition))), static_cast<void>(sizeof(::std::format(__VA_ARGS__)))
#endif
