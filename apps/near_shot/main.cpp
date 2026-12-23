// One picture of a scene, without a window: what `near shot` runs. Contract (docs/FERRAMENTAL.md, section 4):
// summary on stdout, errors on stderr, exit code 0 only on success.

#include "core/assert.h"
#include "core/file.h"
#include "core/jobs.h"
#include "core/log.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "render/picture.h"
#include "render/renderer.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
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
    std::string output;
    std::string assets = "assets";
    std::string cache;
    uint64_t tick = 0;
    nr::platform::Extent size{.width = 1280, .height = 720};
};

constexpr std::string_view kUsage = R"(usage: near_shot --scene FILE --output FILE.png [options]
  --scene FILE    scene to load
  --output FILE   picture to write, PNG
  --tick N        ticks to simulate before the picture, 60 per second (default 0: the scene as loaded)
  --size WxH      picture size (default 1280x720)
  --assets DIR    folder that prefab paths are relative to (default assets)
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
        if (i + 1 >= args.size()) {
            std::println(stderr, "error: {} needs a value\n{}", arg, kUsage);
            return std::nullopt;
        }
        const std::string_view value = args[i + 1];
        if (arg == "--scene") {
            options.scene = value;
        } else if (arg == "--output") {
            options.output = value;
        } else if (arg == "--assets") {
            options.assets = value;
        } else if (arg == "--cache") {
            options.cache = value;
        } else if (arg == "--tick") {
            if (!parse_number(value, options.tick)) {
                std::println(stderr, "error: --tick expects a whole number, got '{}'", value);
                return std::nullopt;
            }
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
    if (options.scene.empty() || options.output.empty()) {
        std::println(stderr, "error: --scene and --output are required\n{}", kUsage);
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
    for (uint64_t i = 0; i < options.tick; ++i) {
        game::tick(world);
    }

    nr::Result<nr::render::Renderer> renderer = nr::render::Renderer::create(
        {.pipeline_cache = options.cache.empty() ? std::filesystem::path()
                                                 : nr::path_from_utf8(options.cache) / "pipelines.bin"});
    if (!report(renderer)) {
        return 1;
    }
    const nr::Result<nr::render::Picture> picture = renderer->capture({}, options.size);
    if (!report(picture) || !report(nr::render::write_png(nr::path_from_utf8(options.output), *picture))) {
        return 1;
    }
    std::println("tick {}, {}x{}, {}", world.tick, picture->width, picture->height, renderer->gpu());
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
