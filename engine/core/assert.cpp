#include "core/assert.h"

#include "core/log.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <thread>
#include <utility>
#include <version>

#if __cpp_lib_stacktrace
#include <stacktrace>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define NR_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define NR_SANITIZED 1
#endif
#endif
#ifndef NR_SANITIZED
#define NR_SANITIZED 0
#endif

namespace nr {
namespace {

std::function<void(const std::string&)> g_on_crash;
std::atomic<bool> g_dying;
thread_local bool t_dying = false;

std::string call_stack(size_t skip) {
#if __cpp_lib_stacktrace
    std::string text;
    for (const auto& entry : std::stacktrace::current(skip + 1, 32)) {
        text += std::format("\n    {}", entry.description());
        if (entry.source_line() != 0) {
            text += std::format(" ({}:{})", entry.source_file(), entry.source_line());
        }
    }
    return text;
#else
    static_cast<void>(skip);
    return "\n    (not available with this compiler)";
#endif
}

// Only the first thread to get here reports; one that fails while reporting ends the process at once.
void enter_death(int exit_code) {
    if (t_dying) {
        std::_Exit(exit_code);
    }
    t_dying = true;
    if (g_dying.exchange(true)) {
        std::this_thread::sleep_for(std::chrono::seconds(30)); // the other thread ends the process before
        std::_Exit(exit_code);
    }
}

[[noreturn]] void die(const char* module, const std::string& what, int exit_code) {
    // The queued messages come out first, so the log reads in order. This one is then written directly.
    log::shutdown();
    log::write(log::Level::Error, module, what);
    if (g_on_crash) {
        g_on_crash(what);
    }
    std::fflush(nullptr);
#ifdef _WIN32
    if (IsDebuggerPresent() != 0) {
        __debugbreak();
    }
#endif
    // Not abort(): on Windows it may open a dialog and hang an unattended run.
    std::_Exit(exit_code);
}

[[noreturn]] void crashed(const std::string& what) {
    enter_death(kCrashExitCode);
    die("crash", std::format("{}\n  call stack:{}", what, call_stack(1)), kCrashExitCode);
}

// std::terminate ends here too, by abort. Its own handler would not do: on Windows each thread has another.
[[noreturn]] void aborted(int /*signal*/) {
    std::string what = "abort was called";
    if (const std::exception_ptr error = std::current_exception()) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& exception) {
            what = std::format("uncaught exception: {}", exception.what());
        } catch (...) {
            what = "uncaught exception of unknown type";
        }
    }
    crashed(what);
}

#ifdef _WIN32
LPTOP_LEVEL_EXCEPTION_FILTER g_runtime_filter = nullptr;

// Unused under a sanitizer, like signaled() below: it reports these better.
[[maybe_unused]] LONG WINAPI unhandled(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
        const char* action = record.ExceptionInformation[0] == 0   ? "reading"
                             : record.ExceptionInformation[0] == 1 ? "writing"
                                                                   : "executing";
        crashed(std::format("access violation {} address {:#x}", action, record.ExceptionInformation[1]));
    }
    if (record.ExceptionCode == 0xE06D7363) { // what the Microsoft runtime throws C++ exceptions with
        // The runtime's own filter makes it the current exception and calls std::terminate, so it gets to
        // aborted(), which can read its message.
        if (g_runtime_filter != nullptr) {
            g_runtime_filter(info);
        }
        crashed("uncaught exception, thrown in the call stack below");
    }
    crashed(std::format("exception {:#010x} at {}", record.ExceptionCode, record.ExceptionAddress));
}
#else
[[maybe_unused]] void signaled(int number) {
    const char* name = number == SIGSEGV  ? "SIGSEGV, invalid memory access"
                       : number == SIGBUS ? "SIGBUS, invalid memory access"
                       : number == SIGFPE ? "SIGFPE, such as a division by zero"
                                          : "SIGILL, invalid instruction";
    crashed(name);
}
#endif

} // namespace

void assert_failed(const char* condition, const std::string& message, std::source_location where) {
    enter_death(kAssertExitCode);
    die("assert",
        std::format("{}:{}: NR_ASSERT({}) failed: {}\n  in {}\n  call stack:{}", where.file_name(),
                    where.line(), condition, message, where.function_name(), call_stack(1)),
        kAssertExitCode);
}

void handle_crashes() {
    std::signal(SIGABRT, aborted);
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    if constexpr (NR_SANITIZED == 0) {
#ifdef _WIN32
        if (const LPTOP_LEVEL_EXCEPTION_FILTER previous = SetUnhandledExceptionFilter(unhandled);
            previous != unhandled) {
            g_runtime_filter = previous;
        }
#else
        for (const int number : {SIGSEGV, SIGBUS, SIGFPE, SIGILL}) {
            std::signal(number, signaled);
        }
#endif
    }
}

void on_crash(std::function<void(const std::string& what)> handler) {
    g_on_crash = std::move(handler);
}

} // namespace nr
