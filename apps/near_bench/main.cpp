// Measures a scene that plays by itself, without a window: what `near bench` runs, several times. One tick
// and one frame at a time, as fast as they go. Contract (docs/FERRAMENTAL.md, section 4): summary on stdout,
// errors on stderr, exit code 0 only on success.

#include "core/assert.h"
#include "core/file.h"
#include "core/jobs.h"
#include "core/log.h"
#include "core/time.h"
#include "data/json.h"
#include "game/present/camera.h"
#include "game/present/extract.h"
#include "game/present/hud.h"
#include "game/sim/bot.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "render/renderer.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "ui/ui.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr int kUsageError = 2;

struct Options {
    std::string scene;
    std::string output;
    std::string assets = "assets";
    std::string cooked = ".near/cooked";
    std::string cache;
    uint32_t players = 0;
    uint32_t bots = 0;
    uint32_t warmup = 60;
    uint32_t frames = 600;
    uint32_t slow_us = 0;
    nr::platform::Extent size{.width = 1920, .height = 1080};
};

constexpr std::string_view kUsage = R"(usage: near_bench --scene FILE --output FILE.json [options]
  --scene FILE    scene to load
  --output FILE   times to write, in milliseconds
  --bots K        players who play by themselves, in slots 0..K-1 (0..4)
  --players K     the screen as the first K of them see it, instead of the scene's camera
  --warmup N      ticks before measuring (default 60)
  --frames N      frames to measure, of one tick each (default 600)
  --slow-us N     waste N microseconds in every tick, to prove that a comparison notices
  --assets DIR    folder that the paths of prefabs are relative to (default assets)
  --cooked DIR    folder where near_cooker put the models (default .near/cooked)
  --cache DIR     folder for what is faster to reuse, such as compiled pipelines (default: none))";

bool parse_number(std::string_view text, uint32_t& value) {
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && end == text.data() + text.size();
}

std::optional<Options> parse_options(const std::vector<std::string_view>& args) {
    Options options;
    for (size_t i = 0; i < args.size(); i += 2) {
        const std::string_view arg = args[i];
        if (i + 1 >= args.size()) {
            std::println(stderr, "error: {} needs a value\n{}", arg, kUsage);
            return std::nullopt;
        }
        const std::string_view value = args[i + 1];
        uint32_t* number = arg == "--players"   ? &options.players
                           : arg == "--bots"    ? &options.bots
                           : arg == "--warmup"  ? &options.warmup
                           : arg == "--frames"  ? &options.frames
                           : arg == "--slow-us" ? &options.slow_us
                                                : nullptr;
        if (number != nullptr) {
            if (!parse_number(value, *number)) {
                std::println(stderr, "error: {} expects a whole number, got '{}'", arg, value);
                return std::nullopt;
            }
        } else if (arg == "--scene") {
            options.scene = value;
        } else if (arg == "--output") {
            options.output = value;
        } else if (arg == "--assets") {
            options.assets = value;
        } else if (arg == "--cooked") {
            options.cooked = value;
        } else if (arg == "--cache") {
            options.cache = value;
        } else {
            std::println(stderr, "error: unknown option '{}'\n{}", arg, kUsage);
            return std::nullopt;
        }
    }
    if (options.scene.empty() || options.output.empty() || options.frames == 0) {
        std::println(stderr, "error: --scene, --output and at least one frame are required\n{}", kUsage);
        return std::nullopt;
    }
    if (options.bots > 4 || options.players > options.bots) {
        std::println(stderr, "error: --bots expects 0..4, and --players no more than the bots");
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

// The times of one part of the frame, one for each frame.
struct Series {
    std::string name;
    std::vector<double> milliseconds;
};

class Times {
public:
    void add(std::string_view name, double milliseconds) {
        auto found = std::ranges::find(series_, name, &Series::name);
        if (found == series_.end()) {
            series_.push_back({.name = std::string(name), .milliseconds = {}});
            found = series_.end() - 1;
        }
        found->milliseconds.push_back(milliseconds);
    }

    // {"tick": {"p50": 0.1, "p99": 0.2, "max": 0.3}, ...}
    nr::json::Value summary() {
        nr::json::Value all = nr::json::Value::object();
        for (Series& series : series_) {
            std::vector<double>& times = series.milliseconds;
            std::ranges::sort(times);
            const auto at = [&](size_t percent) {
                return nr::json::Value::from_double(times[(times.size() - 1) * percent / 100]);
            };
            nr::json::Value one = nr::json::Value::object();
            one.add("p50", at(50));
            one.add("p99", at(99));
            one.add("max", at(100));
            all.add(series.name, std::move(one));
        }
        return all;
    }

private:
    std::vector<Series> series_; // in the order they first appeared
};

void waste(uint32_t microseconds) {
    const nr::Stopwatch watch;
    while (watch.seconds() * 1e6 < microseconds) {
    }
}

int run(const Options& options) {
    const nr::Result<std::string> scene = nr::read_text(nr::path_from_utf8(options.scene));
    if (!report(scene)) {
        return 1;
    }
    // Before the World, which uses it until it is gone.
    nr::JobSystem jobs(nr::JobSystem::default_worker_count());
    nr::physics::initialize();
    nr::World world(game::make_schema(), 1);
    nr::physics::attach(world, jobs);
    nr::Assets assets(nr::path_from_utf8(options.assets));
    world.assets = &assets;
    if (!report(nr::load_scene_text(world, *scene, options.scene))) {
        return 1;
    }
    nr::Result<nr::render::Renderer> renderer = nr::render::Renderer::create(
        {.pipeline_cache = options.cache.empty() ? std::filesystem::path()
                                                 : nr::path_from_utf8(options.cache) / "pipelines.bin"});
    if (!report(renderer)) {
        return 1;
    }
    game::Extractor extractor(game::loader_for(*renderer), {.assets = nr::path_from_utf8(options.assets),
                                                            .cooked = nr::path_from_utf8(options.cooked)});

    const nr::Result<std::unique_ptr<nr::ui::Ui>> ui =
        nr::ui::Ui::create({.assets = nr::path_from_utf8(options.assets),
                            .cooked = nr::path_from_utf8(options.cooked),
                            .renderer = &*renderer});
    if (!report(ui)) {
        return 1;
    }
    nr::Result<game::Hud> hud = game::Hud::open(**ui);
    if (!report(hud)) {
        return 1;
    }

    Times times;
    game::Bots bots;
    std::vector<nr::SlotCommand> commands;
    std::vector<game::PlayerLook> looks;
    nr::render::Frame frame;
    for (uint32_t i = 0; i < options.warmup + options.frames; ++i) {
        commands.clear();
        for (uint32_t bot = 0; bot < options.bots; ++bot) {
            const auto slot = static_cast<uint8_t>(bot);
            commands.push_back({slot, bots.command(world, slot, bot == 0)});
        }
        const nr::Stopwatch ticking;
        game::tick(world, commands);
        waste(options.slow_us);
        const double tick = ticking.milliseconds();

        const nr::Stopwatch extracting;
        if (!report(extractor.capture(world))) {
            return 1;
        }
        extractor.extract(1.f, frame);
        looks.clear();
        for (uint32_t player = 0; player < options.players; ++player) {
            const nr::SlotCommand& command = commands[player];
            looks.push_back(
                {.slot = command.slot, .yaw = nr::yaw_of(command.command), .pitch = game::kStartPitch});
        }
        frame.views = game::player_views(world, extractor, looks, 1.f);
        if (frame.views.empty()) {
            const nr::Result<nr::render::Camera> camera = extractor.camera();
            if (!report(camera)) {
                return 1;
            }
            frame.views = {{.camera = *camera}};
        }
        const double extract = extracting.milliseconds();

        const nr::Stopwatch drawing;
        if (options.players > 0) {
            (*ui)->begin_frame(nr::kTickSeconds);
            frame.ui.clear();
            hud->draw(world, frame.views, options.size, frame.ui);
        }
        const double interface = drawing.milliseconds();

        frame.quality = extractor.quality(frame.views.size());
        if (!report(renderer->draw_unseen(frame, options.size))) {
            return 1;
        }
        if (i < options.warmup) {
            continue;
        }
        times.add("tick", tick);
        times.add("extract", extract);
        times.add("hud", interface);
        times.add("record", renderer->record_milliseconds());
        times.add("cpu", tick + extract + interface + renderer->record_milliseconds());
        for (const nr::render::GpuTime& time : renderer->gpu_times()) {
            times.add(std::format("gpu {}", time.pass), time.milliseconds);
        }
    }

    nr::Snapshot snapshot;
    world.save(snapshot);
    nr::json::Value result = nr::json::Value::object();
    result.add("gpu", nr::json::Value::from_string(std::string(renderer->gpu())));
    result.add("hash", nr::json::Value::from_string(std::format("{:016x}", nr::hash_snapshot(snapshot))));
    uint64_t triangles = 0;
    for (const nr::render::ViewStats& view : renderer->view_stats()) {
        triangles += view.triangles;
    }
    result.add("triangles", nr::json::Value::from_int(static_cast<int64_t>(triangles)));
    result.add("memory_mib",
               nr::json::Value::from_int(static_cast<int64_t>(renderer->gpu_memory_bytes() >> 20)));
    result.add("ms", times.summary());
    if (!report(nr::write_text_atomic(nr::path_from_utf8(options.output), nr::json::write(result)))) {
        return 1;
    }
    std::println("tick {}, {} frames, {}", world.tick, options.frames, renderer->gpu());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    nr::handle_crashes();
    nr::log::init({.console_level = nr::log::Level::Warn, .jsonl_path = {}});
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    const std::optional<Options> options = parse_options(args);
    const int code = options ? run(*options) : kUsageError;
    nr::log::shutdown();
    return code;
}
