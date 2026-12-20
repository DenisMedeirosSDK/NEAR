#include "support/death.h"

#include "core/arena.h"
#include "core/assert.h"
#include "core/log.h"
#include "support/temp_dir.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <thread>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace death {
namespace {

std::string g_executable;

void assert_with_queued_log() {
    nr::log::init();
    for (int i = 0; i < 100; ++i) {
        nr::log::info("test", "queued {}", i);
    }
    const int lives = -1;
    NR_ASSERT(lives >= 0, "lives is {}", lives);
}

void arena_overflow() {
    nr::Arena arena(64, "frame");
    arena.allocate(32, 1);
    arena.allocate(100, 1);
}

// Each sanitizer must catch a planted bug; volatile keeps the optimizer from removing it.
void heap_overflow() {
    volatile int index = 10;
    // A volatile pointer: otherwise clang removes the whole new/delete pair, and the bug with it.
    int* volatile values = new int[10];
    values[index] = 1;
    delete[] values;
}

void signed_overflow() {
    volatile int value = std::numeric_limits<int>::max();
    value = value + 1;
}

void data_race() {
    int shared = 0;
    std::thread other([&] { shared = 1; });
    shared = 2;
    other.join();
    std::printf("%d\n", shared);
}

const std::map<std::string_view, void (*)()> kCases = {
    {"heap_overflow", heap_overflow},   {"signed_overflow", signed_overflow},
    {"data_race", data_race},           {"assert_with_queued_log", assert_with_queued_log},
    {"arena_overflow", arena_overflow},
};

} // namespace

Outcome run(std::string_view case_name) {
    const TempDir temp;
    const auto file = temp / "stderr.txt";
    std::string command = std::format("\"{}\" --death {} 2> \"{}\"", g_executable, case_name, file.string());
#ifdef _WIN32
    command = "\"" + command + "\""; // cmd.exe strips the outer pair of quotes
#endif
    Outcome outcome;
    outcome.exit_code = std::system(command.c_str());
#ifndef _WIN32
    outcome.exit_code = WIFEXITED(outcome.exit_code) ? WEXITSTATUS(outcome.exit_code) : -1;
#endif
    std::ifstream stream(file);
    outcome.output.assign(std::istreambuf_iterator<char>(stream), {});
    stream.close();
    return outcome;
}

bool handle_child(int argc, char** argv) {
    g_executable = std::filesystem::absolute(argv[0]).string();
    if (argc < 3 || std::string_view(argv[1]) != "--death") {
        return false;
    }
    const auto found = kCases.find(argv[2]);
    if (found == kCases.end()) {
        std::fprintf(stderr, "unknown death case %s\n", argv[2]);
        std::exit(2);
    }
    found->second();
    return true;
}

} // namespace death
