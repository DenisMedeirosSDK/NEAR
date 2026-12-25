// The editor in a window, or in one picture of it: what `near edit` runs. Contract (docs/FERRAMENTAL.md,
// section 4): summary on stdout, errors on stderr, exit code 0 only on success.

#include "assets/picture.h"
#include "core/assert.h"
#include "core/file.h"
#include "core/log.h"
#include "core/time.h"
#include "editor/document.h"
#include "editor/editor.h"
#include "game/present/changes.h"
#include "game/sim/schema.h"
#include "platform/platform.h"
#include "render/renderer.h"

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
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
constexpr double kWatchSeconds = 0.1;

struct Options {
    std::string scene;
    std::string select;
    std::string shot;
    std::string assets = "assets";
    std::string cooked = ".near/cooked";
    std::string cache;
    std::string video_driver;
    std::string watch;
    std::string game;
    std::string drafts;
    std::vector<std::string> game_arguments;
    std::optional<uint64_t> frames;
    nr::platform::Extent size{.width = 1600, .height = 900};
};

constexpr std::string_view kUsage =
    R"(usage: near_editor --scene PATH [options]
  --scene PATH    scene to open, relative to the assets, such as scenes/arena.json
  --select NAME   start with this entity selected, and look at it
  --shot FILE     write a picture of the editor, PNG, and leave; opens no window
  --size WxH      of the window or of the picture (default 1600x900)
  --frames N      leave after N frames (default: when the window closes)
  --video-driver D  SDL video driver; offscreen needs no display (default: SDL's choice)
  --watch FILE    where near edit says which files changed (default: none)
  --game FILE     near_game, for the button that plays (default: no button)
  --drafts DIR    where scenes that were not saved are written, to be played
  -- ARGUMENTS    all that follow are for the game
  --assets DIR    folder of the sources (default assets)
  --cooked DIR    folder where near_cooker put the models (default .near/cooked)
  --cache DIR     folder for what is faster to reuse, such as compiled pipelines (default: none))";

template <class T>
bool parse_number(std::string_view text, T& value) {
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && end == text.data() + text.size();
}

bool parse_size(std::string_view text, nr::platform::Extent& size) {
    const size_t x = text.find('x');
    return x != std::string_view::npos && parse_number(text.substr(0, x), size.width) &&
           parse_number(text.substr(x + 1), size.height) && size.width >= 1 && size.width <= 16384 &&
           size.height >= 1 && size.height <= 16384;
}

std::optional<Options> parse_options(const std::vector<std::string_view>& args) {
    Options options;
    for (size_t i = 0; i < args.size(); i += 2) {
        const std::string_view arg = args[i];
        if (arg == "--") {
            options.game_arguments.assign(args.begin() + static_cast<std::ptrdiff_t>(i) + 1, args.end());
            break;
        }
        if (i + 1 >= args.size()) {
            std::println(stderr, "error: {} needs a value\n{}", arg, kUsage);
            return std::nullopt;
        }
        const std::string_view value = args[i + 1];
        if (arg == "--scene") {
            options.scene = value;
        } else if (arg == "--select") {
            options.select = value;
        } else if (arg == "--shot") {
            options.shot = value;
        } else if (arg == "--assets") {
            options.assets = value;
        } else if (arg == "--cooked") {
            options.cooked = value;
        } else if (arg == "--cache") {
            options.cache = value;
        } else if (arg == "--video-driver") {
            options.video_driver = value;
        } else if (arg == "--watch") {
            options.watch = value;
        } else if (arg == "--game") {
            options.game = value;
        } else if (arg == "--drafts") {
            options.drafts = value;
        } else if (arg == "--frames") {
            uint64_t frames = 0;
            if (!parse_number(value, frames)) {
                std::println(stderr, "error: --frames expects a whole number, got '{}'", value);
                return std::nullopt;
            }
            options.frames = frames;
        } else if (arg == "--size") {
            if (!parse_size(value, options.size)) {
                std::println(stderr, "error: --size expects WIDTHxHEIGHT, each 1..16384, got '{}'", value);
                return std::nullopt;
            }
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

template <class T>
bool report(const nr::Result<T>& result) {
    if (!result) {
        std::println(stderr, "error: {}", result.error().to_string());
    }
    return static_cast<bool>(result);
}

std::filesystem::path pipeline_cache(const Options& options) {
    return options.cache.empty() ? std::filesystem::path()
                                 : nr::path_from_utf8(options.cache) / "pipelines.bin";
}

nr::Result<std::unique_ptr<nr::editor::Editor>> open_editor(const Options& options,
                                                            nr::render::Renderer& renderer) {
    nr::Result<nr::editor::Document> document =
        nr::editor::Document::open(game::make_schema(), nr::path_from_utf8(options.assets), options.scene);
    if (!document) {
        return std::unexpected(std::move(document).error());
    }
    nr::Result<std::unique_ptr<nr::editor::Editor>> editor = nr::editor::Editor::create(
        std::move(*document), renderer,
        {.assets = nr::path_from_utf8(options.assets), .cooked = nr::path_from_utf8(options.cooked)},
        {.game = nr::path_from_utf8(options.game),
         .drafts = nr::path_from_utf8(options.drafts),
         .arguments = options.game_arguments});
    if (editor && !options.select.empty()) {
        if (nr::Result<void> selected = (*editor)->select(options.select); !selected) {
            return std::unexpected(std::move(selected).error());
        }
        (*editor)->look_at_selected();
    }
    return editor;
}

int run_shot(const Options& options) {
    nr::Result<nr::render::Renderer> renderer =
        nr::render::Renderer::create({.pipeline_cache = pipeline_cache(options)});
    if (!report(renderer)) {
        return 1;
    }
    const nr::Result<std::unique_ptr<nr::editor::Editor>> editor = open_editor(options, *renderer);
    if (!report(editor)) {
        return 1;
    }
    // ImGui needs some frames to measure its windows and to scroll.
    for (int i = 0; i < 4; ++i) {
        (*editor)->update({.mouse = {}, .typing = {}, .keyboard = {}, .size = options.size});
    }
    const nr::Result<nr::assets::Picture> picture = renderer->capture((*editor)->frame(), options.size);
    if (!report(picture) || !report(nr::assets::write_png(nr::path_from_utf8(options.shot), *picture))) {
        return 1;
    }
    std::println("{}x{}, {}", picture->width, picture->height, renderer->gpu());
    return 0;
}

int run_window(const Options& options) {
    nr::Result<nr::platform::Platform> platform =
        nr::platform::Platform::create({.video_driver = options.video_driver, .gamepads = false});
    if (!report(platform)) {
        return 1;
    }
    nr::Result<nr::platform::Window> window = nr::platform::Window::create(
        *platform, {.title = "NEAR - " + options.scene, .size = options.size, .vulkan = true});
    if (!report(window)) {
        return 1;
    }
    nr::Result<nr::render::Renderer> renderer = nr::render::Renderer::create(
        {.platform = &*platform, .window = &*window, .pipeline_cache = pipeline_cache(options)});
    if (!report(renderer)) {
        return 1;
    }
    const nr::Result<std::unique_ptr<nr::editor::Editor>> editor = open_editor(options, *renderer);
    if (!report(editor)) {
        return 1;
    }
    nr::platform::Extent size = window->pixel_size();
    const double wanted = 1.0 / window->refresh_rate();
    nr::Stopwatch clock;
    game::Changes changes(nr::path_from_utf8(options.watch));
    nr::Stopwatch watch_clock;
    uint64_t frames = 0;
    bool changed = false;
    while (!options.frames || frames < *options.frames) {
        const nr::platform::Events events = platform->poll();
        if (events.quit) {
            (*editor)->leave();
        }
        if ((*editor)->left()) {
            break;
        }
        if (events.resized) {
            size = window->pixel_size();
            renderer->resize(size);
        }
        if (window->minimized() || size.width == 0 || size.height == 0) {
            nr::platform::Platform::wait(0.1);
            clock.restart();
            continue;
        }
        const double seconds = clock.seconds();
        clock.restart();
        if (!options.watch.empty() && watch_clock.seconds() >= kWatchSeconds) {
            watch_clock.restart();
            for (const game::Change& change : changes.poll()) {
                (*editor)->hear(change);
            }
        }
        (*editor)->update({.mouse = events.mouse,
                           .typing = events.typing,
                           .keyboard = platform->devices().keyboard,
                           .size = size,
                           .seconds = static_cast<float>(seconds)});
        const nr::render::UiWants wants = renderer->ui_wants();
        window->accept_text(wants.text);
        window->capture_mouse((*editor)->flying());
        platform->set_cursor(wants.cursor);
        if (!report(renderer->draw((*editor)->frame()))) {
            return 1;
        }
        if (const bool now = (*editor)->document().changed(); now != changed) {
            changed = now;
            window->set_title("NEAR - " + options.scene + (changed ? " *" : ""));
        }
        ++frames;
        // Mailbox presentation does not wait for the display, so without a limit it would spin.
        if (const double left = wanted - clock.seconds(); left > 0.0) {
            nr::platform::Platform::sleep(left);
        }
    }
    std::println("{} frames, {}", frames, renderer->gpu());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    nr::handle_crashes();
    nr::log::init({.console_level = nr::log::Level::Warn, .jsonl_path = {}});
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    const std::optional<Options> options = parse_options(args);
    const int code = !options                 ? kUsageError
                     : !options->shot.empty() ? run_shot(*options)
                                              : run_window(*options);
    nr::log::shutdown();
    return code;
}
