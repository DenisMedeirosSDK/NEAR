// Simulation without window or GPU: what `near sim` runs, the base of tests and, later, the dedicated host.
// Contract (docs/FERRAMENTAL.md, section 4): summary on stdout, errors on stderr, exit code 0 only on
// success.

#include "core/assert.h"
#include "core/file.h"
#include "core/log.h"
#include "core/time.h"
#include "data/json.h"
#include "game/sim/components.h"
#include "game/sim/tick.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr int kUsageError = 2;

struct Options {
    std::string scene;
    uint64_t ticks = 600;
    uint64_t seed = 1;
    std::string dump;
};

constexpr std::string_view kUsage = R"(usage: near_headless --scene FILE [--ticks N] [--seed S] [--dump FILE]
  --scene FILE   scene to load (JSON)
  --ticks N      ticks to simulate, 60 per second (default 600)
  --seed S       seed of the World's RNG (default 1)
  --dump FILE    write the final state as JSON)";

std::optional<uint64_t> parse_number(std::string_view text) {
    uint64_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<Options> parse_options(const std::vector<std::string_view>& args) {
    Options options;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        const bool has_value = i + 1 < args.size();
        if (!has_value) {
            std::println(stderr, "error: {} needs a value\n{}", arg, kUsage);
            return std::nullopt;
        }
        const std::string_view value = args[++i];
        if (arg == "--scene") {
            options.scene = value;
        } else if (arg == "--dump") {
            options.dump = value;
        } else if (arg == "--ticks" || arg == "--seed") {
            const std::optional<uint64_t> number = parse_number(value);
            if (!number) {
                std::println(stderr, "error: {} expects a whole number, got '{}'", arg, value);
                return std::nullopt;
            }
            (arg == "--ticks" ? options.ticks : options.seed) = *number;
        } else {
            std::println(stderr, "error: unknown option '{}'\n{}", arg, kUsage);
            return std::nullopt;
        }
    }
    if (options.scene.empty()) {
        std::println(stderr, "error: --scene is required\n{}", kUsage);
        return std::nullopt;
    }
    return options;
}

int run(const Options& options) {
    nr::Result<std::string> text = nr::read_text(nr::path_from_utf8(options.scene));
    if (!text) {
        std::println(stderr, "error: {}", text.error().to_string());
        return 1;
    }
    nr::World world(game::make_component_table(), options.seed);
    if (nr::Result<void> loaded = nr::load_scene_text(world, *text, options.scene); !loaded) {
        std::println(stderr, "error: {}", loaded.error().to_string());
        return 1;
    }

    const nr::Stopwatch watch;
    for (uint64_t i = 0; i < options.ticks; ++i) {
        game::tick(world);
    }
    const double milliseconds = watch.milliseconds();

    if (!options.dump.empty()) {
        const std::string dump = nr::json::write(nr::dump_world(world));
        if (nr::Result<void> written = nr::write_text_atomic(nr::path_from_utf8(options.dump), dump);
            !written) {
            std::println(stderr, "error: {}", written.error().to_string());
            return 1;
        }
    }
    const auto entities = world.registry.view<nr::Name>().size();
    nr::Snapshot snapshot;
    world.save(snapshot);
    std::println("tick {}, {} entities, hash {:016x}, {:.4f} ms per tick", world.tick, entities,
                 nr::hash_snapshot(snapshot),
                 options.ticks == 0 ? 0.0 : milliseconds / static_cast<double>(options.ticks));
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    nr::disable_crash_dialogs();
    nr::log::init({.console_level = nr::log::Level::Warn, .jsonl_path = {}});
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    const std::optional<Options> options = parse_options(args);
    const int code = options ? run(*options) : kUsageError;
    nr::log::shutdown();
    return code;
}
