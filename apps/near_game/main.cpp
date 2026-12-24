// The game with a window: what `near run` opens. The simulation runs in fixed ticks paced by real time.
// Contract (docs/FERRAMENTAL.md,
// section 4): errors on stderr, exit code 0 only on success.

#include "core/assert.h"
#include "core/file.h"
#include "core/jobs.h"
#include "core/log.h"
#include "core/profile.h"
#include "core/time.h"
#include "game/input/controls.h"
#include "game/input/players.h"
#include "game/present/camera.h"
#include "game/present/debug.h"
#include "game/present/extract.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "platform/platform.h"
#include "render/renderer.h"
#include "sim/assets.h"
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
#include <utility>
#include <vector>

namespace {

constexpr int kUsageError = 2;

struct Options {
    std::string scene = "assets/scenes/sandbox.json";
    std::string assets = "assets";
    std::string video_driver;
    std::string cache;
    std::optional<uint64_t> frames;
    std::optional<uint64_t> threads;
    std::optional<uint64_t> fps;
    bool debug = false;
    bool profile = false;
    nr::platform::Extent size{.width = 1280, .height = 720};
    bool hidden = false;
    bool render = true;
};

constexpr std::string_view kUsage = R"(usage: near_game [options]
  --scene FILE    scene to load (default assets/scenes/sandbox.json)
  --assets DIR    folder that the paths of prefabs and models are relative to (default assets)
  --size WxH      window size (default 1280x720)
  --frames N      quit after N frames; for tests (default: when the window closes)
  --fps N         frames per second at most (default: the display's refresh rate)
  --debug         start with the debug panel open (F1 opens and closes it)
  --profile       let Tracy connect, from this machine only
  --threads N     worker threads besides the main one (default: 7, or fewer on a small CPU)
  --video-driver NAME  SDL video driver, such as offscreen, which needs no display
  --cache DIR     folder for what is faster to reuse, such as compiled pipelines (default: none)
  --hidden        do not show the window
  --no-render     do not draw; for machines without a GPU)";

std::optional<uint64_t> parse_number(std::string_view text) {
    uint64_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<nr::platform::Extent> parse_size(std::string_view text) {
    const size_t x = text.find('x');
    if (x == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<uint64_t> width = parse_number(text.substr(0, x));
    const std::optional<uint64_t> height = parse_number(text.substr(x + 1));
    if (!width || !height || *width == 0 || *height == 0 || *width > 16384 || *height > 16384) {
        return std::nullopt;
    }
    return nr::platform::Extent{.width = static_cast<uint32_t>(*width),
                                .height = static_cast<uint32_t>(*height)};
}

std::optional<Options> parse_options(const std::vector<std::string_view>& args) {
    Options options;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "--no-render") {
            options.render = false;
            continue;
        }
        if (arg == "--debug") {
            options.debug = true;
            continue;
        }
        if (arg == "--profile") {
            options.profile = true;
            continue;
        }
        if (arg == "--hidden") {
            options.hidden = true;
            continue;
        }
        if (i + 1 >= args.size()) {
            std::println(stderr, "error: {} needs a value\n{}", arg, kUsage);
            return std::nullopt;
        }
        const std::string_view value = args[++i];
        if (arg == "--scene") {
            options.scene = value;
        } else if (arg == "--assets") {
            options.assets = value;
        } else if (arg == "--cache") {
            options.cache = value;
        } else if (arg == "--video-driver") {
            options.video_driver = value;
        } else if (arg == "--size") {
            const std::optional<nr::platform::Extent> size = parse_size(value);
            if (!size) {
                std::println(stderr, "error: --size expects WIDTHxHEIGHT, each 1..16384, got '{}'", value);
                return std::nullopt;
            }
            options.size = *size;
        } else if (arg == "--frames" || arg == "--threads" || arg == "--fps") {
            const std::optional<uint64_t> number = parse_number(value);
            if (!number) {
                std::println(stderr, "error: {} expects a whole number, got '{}'", arg, value);
                return std::nullopt;
            }
            if (arg == "--fps" && (*number < 1 || *number > 1000)) {
                std::println(stderr, "error: --fps expects 1..1000, got {}", *number);
                return std::nullopt;
            }
            (arg == "--frames"    ? options.frames
             : arg == "--threads" ? options.threads
                                  : options.fps) = number;
        } else {
            std::println(stderr, "error: unknown option '{}'\n{}", arg, kUsage);
            return std::nullopt;
        }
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

// The screen divided between the players that have something to follow in the World.
std::vector<nr::render::View> player_views(const nr::World& world, const game::LocalPlayers& players,
                                           const game::Extractor& extractor, float alpha) {
    std::vector<nr::render::View> views;
    for (const game::LocalPlayer& player : players.players()) {
        if (const nr::Result<nr::Transform> body = extractor.player(player.slot, alpha)) {
            views.push_back({.camera = game::third_person(world, body->position, player.yaw, player.pitch),
                             .rect = {},
                             .slot = player.slot});
        }
    }
    if (!views.empty()) {
        const std::vector<nr::render::Rect> rects =
            nr::render::split_screen(static_cast<uint32_t>(views.size()));
        for (size_t i = 0; i < views.size(); ++i) {
            views[i].rect = rects[i];
        }
    }
    return views;
}

int run(const Options& options) {
    nr::Result<std::string> scene = nr::read_text(nr::path_from_utf8(options.scene));
    if (!report(scene)) {
        return 1;
    }
    // Before the World, which uses it until it is gone.
    nr::JobSystem jobs(options.threads ? static_cast<uint32_t>(std::min<uint64_t>(*options.threads, 255))
                                       : nr::JobSystem::default_worker_count());
    nr::physics::initialize();
    nr::World world(game::make_schema(), 1);
    nr::physics::attach(world, jobs);
    nr::Assets assets(nr::path_from_utf8(options.assets));
    world.assets = &assets;
    if (!report(nr::load_scene_text(world, *scene, options.scene))) {
        return 1;
    }

    const std::filesystem::path controls_path = assets.root() / nr::path_from_utf8(game::kControlsPath);
    const nr::Result<std::string> controls_text = nr::read_text(controls_path);
    if (!report(controls_text)) {
        return 1;
    }
    nr::Result<game::Controls> controls =
        game::read_controls(*controls_text, nr::path_to_utf8(controls_path));
    if (!report(controls)) {
        return 1;
    }
    game::LocalPlayers players(std::move(*controls));

    nr::Result<nr::platform::Platform> platform =
        nr::platform::Platform::create({.video_driver = options.video_driver});
    if (!report(platform)) {
        return 1;
    }
    nr::Result<nr::platform::Window> window =
        nr::platform::Window::create(*platform, {.title = "NEAR - " + options.scene,
                                                 .size = options.size,
                                                 .resizable = true,
                                                 .hidden = options.hidden,
                                                 .vulkan = options.render});
    if (!report(window)) {
        return 1;
    }
    const nr::platform::Extent pixels = window->pixel_size();
    nr::log::info("game", "window {}x{} pixels, video driver {}", pixels.width, pixels.height,
                  platform->video_driver());
    std::optional<nr::render::Renderer> renderer;
    if (options.render) {
        nr::Result<nr::render::Renderer> created = nr::render::Renderer::create(
            {.platform = &*platform,
             .window = &*window,
             .pipeline_cache = options.cache.empty() ? std::filesystem::path()
                                                     : nr::path_from_utf8(options.cache) / "pipelines.bin"});
        if (!report(created)) {
            return 1;
        }
        renderer = std::move(*created);
    }
    game::Extractor extractor(
        [&](std::string_view name, const nr::assets::Model& model) {
            return renderer->add_model(name, model);
        },
        assets.root());
    nr::render::Frame frame;
    std::vector<nr::render::View> scene_view; // until somebody plays
    if (renderer) {
        if (!report(extractor.capture(world))) {
            return 1;
        }
        const nr::Result<nr::render::Camera> camera = extractor.camera();
        if (!report(camera)) {
            return 1;
        }
        scene_view = {{.camera = *camera}};
    }
    const double frame_seconds_wanted =
        1.0 / (options.fps ? static_cast<double>(*options.fps) : window->refresh_rate());

    game::DebugPanel panel{.open = options.debug};
    nr::FixedStep step;
    nr::Stopwatch frame_clock;
    uint64_t frames = 0;
    bool mouse_released = false; // with Esc, until the window is clicked again
    double dropped = 0.0;
    while (!options.frames || frames < *options.frames) {
        NR_FRAME_MARK();
        const nr::platform::Events events = platform->poll();
        if (events.quit) {
            break;
        }
        if (events.resized) {
            const nr::platform::Extent size = window->pixel_size();
            nr::log::info("game", "window resized to {}x{} pixels", size.width, size.height);
            if (renderer) {
                renderer->resize(size);
            }
        }
        ++frames;
        if (window->minimized()) {
            // Nothing to show: the game pauses, and the time away does not count.
            nr::platform::Platform::wait(0.1);
            frame_clock.restart();
            continue;
        }
        const double frame_seconds = frame_clock.seconds();
        frame_clock.restart();
        if ((events.function_keys & 1u) != 0) {
            panel.open = !panel.open;
        }
        mouse_released = (mouse_released || events.escape) && !events.mouse.left;
        const bool mouse_busy = panel.open || mouse_released;
        players.update(platform->devices(), static_cast<float>(frame_seconds), mouse_busy);
        window->capture_mouse(players.uses_mouse() && !mouse_busy);
        const nr::FixedStep::Advance advance = step.advance(frame_seconds);
        if (advance.dropped_seconds > 0.0) {
            dropped += advance.dropped_seconds;
            nr::log::warn("game", "frame took {:.0f} ms; the simulation slowed down and skipped {:.0f} ms",
                          frame_seconds * 1000.0, advance.dropped_seconds * 1000.0);
        }
        for (uint32_t i = 0; i < advance.ticks; ++i) {
            NR_ZONE("tick");
            game::tick(world, players.commands());
            if (renderer && !report(extractor.capture(world))) {
                return 1;
            }
        }
        if (!renderer) {
            nr::platform::Platform::sleep(step.until_next_tick());
            continue;
        }
        NR_ZONE("render");
        // The lines are where the bodies are now, so the meshes go there too instead of in between.
        const float alpha = panel.colliders ? 1.f : static_cast<float>(step.alpha());
        extractor.extract(alpha, frame);
        frame.views = player_views(world, players, extractor, alpha);
        if (frame.views.empty()) {
            frame.views = scene_view;
        }
        frame.lines.clear();
        if (panel.colliders) {
            game::add_colliders(world, frame);
        }
        panel.frame_ms[panel.next] = static_cast<float>(frame_seconds * 1000.0);
        panel.next = (panel.next + 1) % panel.frame_ms.size();
        if (panel.open) {
            renderer->begin_ui(events.mouse, window->pixel_size(), static_cast<float>(frame_seconds));
            game::draw_debug_panel(panel, world, *renderer);
        }
        if (!report(renderer->draw(frame))) {
            return 1;
        }
        // Mailbox presentation does not wait for the display, so without a limit it would spin.
        if (const double left = frame_seconds_wanted - frame_clock.seconds(); left > 0.0) {
            nr::platform::Platform::sleep(left);
        }
    }
    std::println("{} frames, tick {}{}", frames, world.tick,
                 dropped > 0.0 ? std::format(", {:.0f} ms skipped", dropped * 1000.0) : std::string());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    nr::disable_crash_dialogs();
    nr::log::init({.console_level = nr::log::Level::Info, .jsonl_path = {}});
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    const std::optional<Options> options = parse_options(args);
    const bool profile = options && options->profile;
    if (profile) {
        nr::profiler::start(); // before any thread exists, so all of them have names
    }
    const int code = options ? run(*options) : kUsageError;
    if (profile) {
        nr::profiler::stop();
    }
    nr::log::shutdown();
    return code;
}
