// Simulation without window or GPU: what `near sim`, `near replay` and `near net` run, and the base of tests.
// Contract (docs/FERRAMENTAL.md, section 4): summary on stdout, errors on stderr, exit code 0 only on
// success.

#include "assets/effect.h"
#include "assets/material.h"
#include "assets/quality.h"
#include "core/assert.h"
#include "core/file.h"
#include "core/hash.h"
#include "core/jobs.h"
#include "core/log.h"
#include "core/time.h"
#include "data/json.h"
#include "game/config/effects.h"
#include "game/config/sounds.h"
#include "game/input/controls.h"
#include "game/sim/bot.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "network.h"
#include "physics/physics.h"
#include "sim/replay.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

constexpr int kUsageError = 2;

struct Options {
    std::string scene;
    std::optional<uint64_t> ticks;
    std::optional<uint64_t> seed;
    std::optional<uint64_t> threads;
    std::string dump;
    uint64_t bots = 0;
    std::string record;
    std::string replay;
    std::string dump_events;
    std::string load_state;
    std::string save_state;
    std::string assets = "assets";
    std::string check_assets;
    std::optional<uint64_t> clients;
    std::optional<uint64_t> find_seconds;
    uint64_t delay_ms = 0;
    uint64_t jitter_ms = 0;
    uint64_t loss_percent = 0;
    bool verify = false;
    bool fix = false;
};

constexpr std::string_view kUsage =
    R"(usage: near_headless (--scene FILE | --replay FILE | --check-assets DIR) [options]
  --scene FILE    scene to load (JSON)
  --ticks N       ticks to simulate, 60 per second (default 600, or the whole replay)
  --seed S        seed of the World's RNG (default 1, or the replay's)
  --threads N     worker threads besides the main one (default: 7, or fewer on a small CPU); the result is the same
  --dump FILE     write the final state as JSON
  --bots K        players who play by themselves in slots 0..K-1; slot 0 starts the match (not
                  with --replay)
  --record FILE   write a replay: commands and state hashes of every tick
  --replay FILE   play the commands of a replay, on its scene and seed
  --load-state FILE  continue from a saved state of this build instead of the scene as loaded
  --save-state FILE  write the final state, for --load-state
  --verify        with --replay, compare the hashes and stop at the first difference
  --dump-events FILE  write every event of every tick as JSON lines
  --net N         play the scene as a host with N clients, on a network in memory; --bots are the host's
                  players (default 1), and each client has one. The next three are of that network:
  --delay MS      time of each message, one way
  --jitter MS     up to this much more, drawn for each message
  --loss PERCENT  messages that do not arrive
  --find SECONDS  list the games that others host on the local network
  --assets DIR    folder that prefab paths are relative to (default assets)
  --check-assets DIR  load every scene and prefab under DIR and compare each JSON file with its canonical form
  --fix           with --check-assets, rewrite files that load but are not canonical)";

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
        if (arg == "--verify" || arg == "--fix") {
            (arg == "--verify" ? options.verify : options.fix) = true;
            continue;
        }
        if (i + 1 >= args.size()) {
            std::println(stderr, "error: {} needs a value\n{}", arg, kUsage);
            return std::nullopt;
        }
        const std::string_view value = args[++i];
        if (arg == "--scene") {
            options.scene = value;
        } else if (arg == "--dump") {
            options.dump = value;
        } else if (arg == "--record") {
            options.record = value;
        } else if (arg == "--replay") {
            options.replay = value;
        } else if (arg == "--dump-events") {
            options.dump_events = value;
        } else if (arg == "--load-state") {
            options.load_state = value;
        } else if (arg == "--save-state") {
            options.save_state = value;
        } else if (arg == "--assets") {
            options.assets = value;
        } else if (arg == "--check-assets") {
            options.check_assets = value;
        } else if (arg == "--ticks" || arg == "--seed" || arg == "--bots" || arg == "--threads" ||
                   arg == "--net" || arg == "--delay" || arg == "--jitter" || arg == "--loss" ||
                   arg == "--find") {
            const std::optional<uint64_t> number = parse_number(value);
            if (!number) {
                std::println(stderr, "error: {} expects a whole number, got '{}'", arg, value);
                return std::nullopt;
            }
            if (arg == "--ticks") {
                options.ticks = number;
            } else if (arg == "--seed") {
                options.seed = number;
            } else if (arg == "--threads") {
                options.threads = number;
            } else if (arg == "--net") {
                options.clients = number;
            } else if (arg == "--delay") {
                options.delay_ms = *number;
            } else if (arg == "--jitter") {
                options.jitter_ms = *number;
            } else if (arg == "--loss") {
                options.loss_percent = *number;
            } else if (arg == "--find") {
                options.find_seconds = number;
            } else {
                options.bots = *number;
            }
        } else {
            std::println(stderr, "error: unknown option '{}'\n{}", arg, kUsage);
            return std::nullopt;
        }
    }
    if (!options.check_assets.empty() || options.find_seconds) {
        return options;
    }
    if (options.scene.empty() == options.replay.empty()) {
        std::println(stderr, "error: give either --scene, --replay or --check-assets\n{}", kUsage);
        return std::nullopt;
    }
    if (options.bots > nr::kMaxPlayers || (options.bots > 0 && !options.replay.empty())) {
        std::println(stderr, "error: --bots takes 0..{} and cannot be used with --replay", nr::kMaxPlayers);
        return std::nullopt;
    }
    if (options.clients) {
        options.bots = std::max<uint64_t>(options.bots, 1);
        if (options.scene.empty() || *options.clients == 0 ||
            *options.clients + options.bots > nr::kMaxPlayers) {
            std::println(
                stderr, "error: --net needs --scene and at least 1 client; with the host's, up to {} players",
                nr::kMaxPlayers);
            return std::nullopt;
        }
        if (options.loss_percent > 90) {
            std::println(stderr, "error: --loss goes from 0 to 90, got {}", options.loss_percent);
            return std::nullopt;
        }
    }
    if (!options.load_state.empty() && !options.replay.empty()) {
        std::println(stderr,
                     "error: a replay already says which state it starts from; --load-state needs --scene");
        return std::nullopt;
    }
    if (options.verify && options.replay.empty()) {
        std::println(stderr, "error: --verify needs --replay");
        return std::nullopt;
    }
    return options;
}

template <class T>
bool report(const nr::Result<T>& result) {
    if (!result) {
        std::println(stderr, "error: {}", result.error().to_string());
    }
    return static_cast<bool>(result);
}

int run(const Options& options) {
    nr::Replay played;
    std::string scene_path = options.scene;
    if (!options.replay.empty()) {
        nr::Result<std::string> text = nr::read_text(nr::path_from_utf8(options.replay));
        if (!report(text)) {
            return 1;
        }
        nr::Result<nr::Replay> replay = nr::read_replay(*text, options.replay);
        if (!report(replay)) {
            return 1;
        }
        played = std::move(*replay);
        scene_path = played.scene;
    }
    nr::Result<std::string> scene = nr::read_text(nr::path_from_utf8(scene_path));
    if (!report(scene)) {
        return 1;
    }
    const uint64_t scene_hash = nr::hash_string(*scene);
    if (!options.replay.empty() && scene_hash != played.scene_hash) {
        std::println(stderr, "{}: {} changed since the replay was recorded; record it again",
                     options.verify ? "error" : "warning", scene_path);
        if (options.verify) {
            return 1;
        }
    }

    const uint64_t seed = options.seed.value_or(options.replay.empty() ? 1 : played.seed);
    // Before the World, which uses it until it is gone.
    nr::JobSystem jobs(options.threads ? static_cast<uint32_t>(std::min<uint64_t>(*options.threads, 255))
                                       : nr::JobSystem::default_worker_count());
    nr::physics::initialize();
    nr::World world(game::make_schema(), seed);
    nr::physics::attach(world, jobs);
    nr::Assets assets(nr::path_from_utf8(options.assets));
    world.assets = &assets;
    if (!report(nr::load_scene_text(world, *scene, scene_path))) {
        return 1;
    }

    std::filesystem::path state = nr::path_from_utf8(options.load_state);
    if (!played.state.empty()) {
        state = nr::path_from_utf8(options.replay).parent_path() / nr::path_from_utf8(played.state);
    }
    if (!state.empty() && !report(nr::load_state(world, state))) {
        return 1;
    }

    const uint64_t ticks = options.ticks.value_or(options.replay.empty() ? 600 : played.ticks.size());
    nr::Replay recorded{scene_path, scene_hash, seed, {}};
    if (!state.empty() && !options.record.empty()) {
        // Beside the replay, which cannot be played without it.
        const std::filesystem::path copy = nr::path_from_utf8(options.record + ".state");
        if (!report(nr::save_state(world, copy))) {
            return 1;
        }
        recorded.state = nr::path_to_utf8(copy.filename());
    }
    uint64_t compared = 0;
    nr::Snapshot scratch;
    std::string event_lines;
    std::vector<nr::SlotCommand> commands;
    const uint64_t first_tick = world.tick;
    game::Bots bots;
    const nr::Stopwatch watch;
    for (uint64_t i = 0; i < ticks; ++i) {
        commands.clear();
        const nr::ReplayTick* expected = nullptr;
        if (!options.replay.empty()) {
            if (i >= played.ticks.size()) {
                break;
            }
            expected = &played.ticks[i];
            commands = expected->commands;
        }
        for (uint64_t bot = 0; bot < options.bots; ++bot) {
            const auto slot = static_cast<uint8_t>(bot);
            commands.push_back({slot, bots.command(world, slot, slot == 0)});
        }
        nr::log::set_tick(world.tick + 1);
        game::tick(world, commands);
        if (!options.dump_events.empty()) {
            event_lines += nr::write_events(world);
        }
        if (options.verify && expected->hash) {
            if (const auto divergence = nr::compare(*expected, nr::capture_tick(world, commands, scratch))) {
                std::println(stderr, "error: {}", divergence->describe());
                return 1;
            }
            ++compared;
        }
        if (!options.record.empty()) {
            recorded.ticks.push_back(nr::capture_tick(world, commands, scratch));
        }
    }
    const double milliseconds = watch.milliseconds();
    const uint64_t simulated = world.tick - first_tick;

    if (!options.record.empty() &&
        !report(nr::write_text_atomic(nr::path_from_utf8(options.record), nr::write_replay(recorded)))) {
        return 1;
    }
    if (!options.dump_events.empty() &&
        !report(nr::write_text_atomic(nr::path_from_utf8(options.dump_events), event_lines))) {
        return 1;
    }
    if (!options.dump.empty() && !report(nr::write_text_atomic(nr::path_from_utf8(options.dump),
                                                               nr::json::write(nr::dump_world(world))))) {
        return 1;
    }
    if (!options.save_state.empty() &&
        !report(nr::save_state(world, nr::path_from_utf8(options.save_state)))) {
        return 1;
    }
    const auto entities = world.registry.view<nr::Name>().size();
    world.save(scratch);
    std::println("tick {}, {} entities, hash {:016x}, {:.4f} ms per tick{}", world.tick, entities,
                 nr::hash_snapshot(scratch),
                 simulated == 0 ? 0.0 : milliseconds / static_cast<double>(simulated),
                 options.verify ? std::format(", all {} hashes match the replay", compared) : std::string());
    return 0;
}

std::string one_line(const nr::Error& error) {
    std::string line = error.message;
    for (const std::string& context : error.context) {
        line += "; " + context;
    }
    return line;
}

// Every JSON file under the folder: scenes and prefabs must load, and every file must be in canonical form.
// Models are the business of near_cooker. One problem per line on stdout, as "path:line:column: message" when
// the position is known.
int check_assets(const Options& options) {
    const std::filesystem::path root = nr::path_from_utf8(options.check_assets);
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root, error)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            files.push_back(entry.path());
        }
    }
    if (error) {
        std::println(stderr, "error: cannot list {}: {}", options.check_assets, error.message());
        return 1;
    }
    std::ranges::sort(files);
    const nr::Schema schema = game::make_schema();
    nr::Assets assets(root);
    int problems = 0;
    for (const std::filesystem::path& file : files) {
        const std::string logical = nr::path_to_utf8(file.lexically_relative(root));
        const std::string shown = nr::path_to_utf8(root.filename() / file.lexically_relative(root));
        nr::Result<std::string> text = nr::read_text(file);
        if (!text) {
            std::println("{}: {}", shown, text.error().to_string());
            ++problems;
            continue;
        }
        nr::Result<std::string> canonical = std::unexpected(nr::Error{});
        if (logical.starts_with("scenes/")) {
            canonical = nr::format_scene(schema, assets, *text, shown);
        } else if (logical.starts_with("prefabs/")) {
            canonical = nr::format_prefab(schema, assets, *text, shown);
        } else if (logical.starts_with("materials/")) {
            canonical = nr::assets::format_material(root, *text, shown);
        } else if (logical.starts_with("effects/")) {
            canonical = nr::assets::format_effect(*text, shown);
        } else if (logical == game::kEffectsPath) {
            canonical = game::format_effect_book(root, *text, shown);
        } else if (logical == game::kControlsPath) {
            canonical = game::format_controls(*text, shown);
        } else if (logical == game::kSoundsPath) {
            canonical = game::format_sound_book(root, *text, shown);
        } else if (logical == nr::assets::kQualityPath) {
            canonical = nr::assets::format_quality(*text, shown);
        } else {
            nr::Result<nr::json::Value> parsed = nr::json::parse(*text, shown);
            canonical = parsed ? nr::Result<std::string>(nr::json::write(*parsed))
                               : nr::Result<std::string>(std::unexpected(std::move(parsed).error()));
        }
        if (!canonical) {
            std::println("{}", one_line(canonical.error()));
            ++problems;
        } else if (*canonical != *text) {
            if (options.fix && report(nr::write_text_atomic(file, *canonical))) {
                std::println(stderr, "rewrote {}", shown);
            } else {
                std::println("{}: not in canonical form; run: python tools/near.py check --fix", shown);
                ++problems;
            }
        }
    }
    std::println(stderr, "{} asset files checked, {} problem(s)", files.size(), problems);
    return problems == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    nr::handle_crashes();
    nr::log::init({.console_level = nr::log::Level::Warn, .jsonl_path = {}});
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    const std::optional<Options> options = parse_options(args);
    int code = kUsageError;
    if (options && !options->check_assets.empty()) {
        code = check_assets(*options);
    } else if (options && options->find_seconds) {
        code = find_games(options->assets, static_cast<double>(*options->find_seconds));
    } else if (options && options->clients) {
        code = run_network({.scene = options->scene,
                            .assets = options->assets,
                            .ticks = options->ticks.value_or(1800),
                            .seed = options->seed.value_or(1),
                            .clients = *options->clients,
                            .host_players = options->bots,
                            .delay_ms = static_cast<double>(options->delay_ms),
                            .jitter_ms = static_cast<double>(options->jitter_ms),
                            .loss_percent = static_cast<double>(options->loss_percent)});
    } else if (options) {
        code = run(*options);
    }
    nr::log::shutdown();
    return code;
}
