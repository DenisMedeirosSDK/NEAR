#include "core/assert.h"

#include "core/log.h"

#include <cstdio>
#include <cstdlib>
#include <version>

#if __cpp_lib_stacktrace
#include <stacktrace>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

namespace nr {
namespace {

std::string call_stack() {
#if __cpp_lib_stacktrace
    std::string text;
    // Skips this function and assert_failed.
    for (const auto& entry : std::stacktrace::current(2, 32)) {
        text += std::format("\n    {}", entry.description());
        if (entry.source_line() != 0) {
            text += std::format(" ({}:{})", entry.source_file(), entry.source_line());
        }
    }
    return text;
#else
    return "\n    (not available with this compiler)";
#endif
}

} // namespace

void assert_failed(const char* condition, const std::string& message, std::source_location where) {
    // The queued messages come out first, so the log reads in order. The assert itself is then written
    // directly.
    log::shutdown();
    log::write(log::Level::Error, "assert",
               std::format("{}:{}: NR_ASSERT({}) failed: {}\n  in {}\n  call stack:{}", where.file_name(),
                           where.line(), condition, message, where.function_name(), call_stack()));
    std::fflush(nullptr);
#ifdef _WIN32
    if (IsDebuggerPresent() != 0) {
        __debugbreak();
    }
#endif
    // Not abort(): on Windows it may open a dialog and hang an unattended run.
    std::_Exit(kAssertExitCode);
}

void disable_crash_dialogs() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
}

} // namespace nr
