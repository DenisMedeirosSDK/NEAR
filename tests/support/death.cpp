#include "support/death.h"

#include "core/arena.h"
#include "core/assert.h"
#include "core/file.h"
#include "core/log.h"
#include "game/present/report.h"
#include "game/sim/schema.h"
#include "rhi/device.h"
#include "sim/recorder.h"
#include "support/temp_dir.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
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

// A buffer view on a buffer created without texel usage: the validation layers must end the process, and
// their message must name the buffer. Without a usable GPU it prints "no gpu" and returns, and the test is
// skipped.
void vulkan_validation_error() {
    nr::log::init();
    auto device = nr::rhi::Device::create({.validation = true});
    if (!device) {
        std::fprintf(stderr, "no gpu: %s\n", device.error().to_string().c_str());
        return;
    }
    VkDevice handle = (*device)->device();
    const VkBufferCreateInfo buffer_info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                         .size = 256,
                                         .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                         .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VkBuffer buffer = VK_NULL_HANDLE;
    vkCreateBuffer(handle, &buffer_info, nullptr, &buffer);
    (*device)->set_name(buffer, "planted_buffer");
    const VkBufferViewCreateInfo view_info{.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
                                           .buffer = buffer,
                                           .format = VK_FORMAT_R32_SFLOAT,
                                           .range = VK_WHOLE_SIZE};
    VkBufferView view = VK_NULL_HANDLE;
    vkCreateBufferView(handle, &view_info, nullptr, &view);
    std::fprintf(stderr, "the validation layers did not stop the process\n");
    vkDestroyBufferView(handle, view, nullptr);
    vkDestroyBuffer(handle, buffer, nullptr);
}

// Fails in the middle of its third tick. Prints where the report is.
void crash_report() {
    nr::Recorder recorder({"none.json", 0, 1, {}});
    nr::on_crash([&](const std::string& what) {
        const auto folder =
            std::filesystem::temp_directory_path() /
            std::format("near_crash_{}", std::hash<std::thread::id>{}(std::this_thread::get_id()));
        const auto written = game::write_report(folder, {.replay = &recorder.replay(), .crash = what});
        std::fprintf(stderr, "report: %s\n",
                     written ? nr::path_to_utf8(*written).c_str() : written.error().to_string().c_str());
    });
    nr::World world(game::make_schema());
    for (int i = 0; i < 3; ++i) {
        recorder.before_tick(world, {});
        world.begin_tick({});
#if NR_ASSERTS
        NR_ASSERT(world.tick < 3, "planted in tick {}", world.tick);
#else
        // ship has no asserts, but what still breaks there has to leave a report too.
        if (world.tick == 3) {
            throw std::runtime_error(std::format("planted in tick {}", world.tick));
        }
#endif
        world.flush();
        recorder.after_tick(world);
    }
}

void invalid_access() {
    nr::on_crash([](const std::string&) { std::fprintf(stderr, "handler ran\n"); });
    int* volatile nowhere = nullptr;
    *nowhere = 1; // NOLINT(clang-analyzer-core.NullDereference)
}

// As a call through an object that is gone does.
void jump_to_nowhere() {
    static int data = 0;
    void (*volatile nowhere)() = reinterpret_cast<void (*)()>(&data);
    nowhere();
    std::fprintf(stderr, "still running\n"); // so that the call is not the last thing, and stays a call
}

void uncaught_exception() {
    std::thread([] { throw std::runtime_error("planted"); }).join();
}

const std::map<std::string_view, void (*)()> kCases = {
    {"heap_overflow", heap_overflow},
    {"signed_overflow", signed_overflow},
    {"data_race", data_race},
    {"assert_with_queued_log", assert_with_queued_log},
    {"arena_overflow", arena_overflow},
    {"vulkan_validation_error", vulkan_validation_error},
    {"crash_report", crash_report},
    {"invalid_access", invalid_access},
    {"jump_to_nowhere", jump_to_nowhere},
    {"uncaught_exception", uncaught_exception},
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
