// One picture of a scene or of a document of the interface, without a window: what `near shot` runs. Contract
// (docs/FERRAMENTAL.md, section 4): summary on stdout, errors on stderr, exit code 0 only on success.

#include "assets/picture.h"
#include "core/assert.h"
#include "core/file.h"
#include "core/jobs.h"
#include "core/log.h"
#include "game/present/camera.h"
#include "game/present/debug.h"
#include "game/present/extract.h"
#include "game/present/hud.h"
#include "game/sim/bot.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "render/renderer.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "ui/ui.h"

#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr int kUsageError = 2;

struct Options {
    std::string scene;
    std::string document;
    std::string data;
    bool check_documents = false;
    std::string output;
    std::string assets = "assets";
    std::string cooked = ".near/cooked";
    std::string cache;
    std::string camera;
    std::string load_state;
    uint32_t players = 0;
    bool bots = false;
    bool physics = false;
    bool nav = false;
    uint64_t tick = 0;
    nr::platform::Extent size{.width = 1280, .height = 720};
};

constexpr std::string_view kUsage =
    R"(usage: near_shot (--scene FILE | --document PATH) --output FILE.png [options]
       near_shot --check-documents [options]
  --scene FILE    scene to load
  --document PATH a document of the interface, relative to the assets, such as ui/sample.rml
  --data FILE     JSON with what the document shows (default: the .json next to it with the same name)
  --check-documents  open every document in ui/ with its example, without a GPU, and list what is wrong
  --output FILE   picture to write, PNG
  --tick N        ticks to simulate before the picture, 60 per second (default 0: the scene as loaded)
  --camera C      an entity with a viewpoint, or X,Y,Z:X,Y,Z for a position and what it looks at (default: the
                  scene's first viewpoint)
  --players K     the screen as K players see it, from slots 0..K-1 (1..4), instead of one camera;
                  they do nothing, and appear at tick 1
  --load-state FILE  a saved state of this build instead of the scene as loaded
  --bots          the players of --players play, and start the match
  --physics       also the colliders, as lines: green awake, dark blue asleep, grey-blue static, violet kinematic,
                  orange sensors; darker where something hides them
  --nav           also where players can walk, as lines: yellow at the border, blue inside, magenta at doors
  --size WxH      picture size (default 1280x720)
  --assets DIR    folder that the paths of prefabs are relative to (default assets)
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
        if (arg == "--physics" || arg == "--nav" || arg == "--bots" || arg == "--check-documents") {
            (arg == "--bots"      ? options.bots
             : arg == "--physics" ? options.physics
             : arg == "--nav"     ? options.nav
                                  : options.check_documents) = true;
            --i; // it has no value
            continue;
        }
        if (i + 1 >= args.size()) {
            std::println(stderr, "error: {} needs a value\n{}", arg, kUsage);
            return std::nullopt;
        }
        const std::string_view value = args[i + 1];
        if (arg == "--scene") {
            options.scene = value;
        } else if (arg == "--document") {
            options.document = value;
        } else if (arg == "--data") {
            options.data = value;
        } else if (arg == "--output") {
            options.output = value;
        } else if (arg == "--assets") {
            options.assets = value;
        } else if (arg == "--cooked") {
            options.cooked = value;
        } else if (arg == "--cache") {
            options.cache = value;
        } else if (arg == "--camera") {
            options.camera = value;
        } else if (arg == "--load-state") {
            options.load_state = value;
        } else if (arg == "--players") {
            if (!parse_number(value, options.players) || options.players < 1 || options.players > 4) {
                std::println(stderr, "error: --players expects 1..4, got '{}'", value);
                return std::nullopt;
            }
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
    if (options.players > 0 && !options.camera.empty()) {
        std::println(stderr, "error: give either --camera or --players");
        return std::nullopt;
    }
    if (options.bots && options.players == 0) {
        std::println(stderr, "error: --bots needs --players");
        return std::nullopt;
    }
    if (options.check_documents) {
        return options;
    }
    if (options.scene.empty() == options.document.empty() || options.output.empty()) {
        std::println(stderr, "error: --output and either --scene or --document are required\n{}", kUsage);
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

// "0,6,12:0,1,0". Empty when the text is not that.
std::optional<nr::render::Camera> parse_camera(std::string_view text) {
    std::array<float, 6> numbers{};
    for (size_t i = 0; i < numbers.size(); ++i) {
        const char separator = i == 2 ? ':' : ',';
        const size_t end = i == 5 ? text.size() : text.find(separator);
        if (end == std::string_view::npos || !parse_number(text.substr(0, end), numbers[i])) {
            return std::nullopt;
        }
        text.remove_prefix(i == 5 ? end : end + 1);
    }
    const nr::Vec3 position{numbers[0], numbers[1], numbers[2]};
    const nr::Vec3 target{numbers[3], numbers[4], numbers[5]};
    if (position == target) {
        return std::nullopt;
    }
    return nr::render::look_from(position, target);
}

nr::Result<std::vector<nr::render::View>> choose_views(const Options& options, const nr::World& world,
                                                       const game::Extractor& extractor,
                                                       std::span<const nr::SlotCommand> commands) {
    std::vector<nr::render::View> views;
    if (options.players > 0) {
        std::vector<game::PlayerLook> looks;
        looks.reserve(options.players);
        for (const nr::SlotCommand& command : commands) {
            looks.push_back(
                {.slot = command.slot, .yaw = nr::yaw_of(command.command), .pitch = game::kStartPitch});
        }
        views = game::player_views(world, extractor, looks, 1.f);
        if (views.size() < options.players) {
            return nr::fail(
                "only {} of {} players are in the scene; they appear at the end of the first tick "
                "(use --tick 1 or more), where the scene has a player_start for their slot",
                views.size(), options.players);
        }
        return views;
    }
    if (const std::optional<nr::render::Camera> camera = parse_camera(options.camera)) {
        views.push_back({.camera = *camera});
        return views;
    }
    const nr::Result<nr::render::Camera> camera = extractor.camera(options.camera);
    if (!camera) {
        return std::unexpected(camera.error());
    }
    views.push_back({.camera = *camera});
    return views;
}

nr::Result<nr::render::Renderer> make_renderer(const Options& options) {
    return nr::render::Renderer::create(
        {.pipeline_cache = options.cache.empty() ? std::filesystem::path()
                                                 : nr::path_from_utf8(options.cache) / "pipelines.bin"});
}

int check_documents(const Options& options) {
    const std::vector<std::string> problems =
        nr::ui::check_documents(nr::path_from_utf8(options.assets), nr::path_from_utf8(options.cooked));
    for (const std::string& problem : problems) {
        std::println("{}", problem);
    }
    return problems.empty() ? 0 : 1;
}

nr::Result<nr::json::Value> document_data(const Options& options, const std::filesystem::path& assets) {
    if (options.data.empty()) {
        return nr::ui::example_data(assets, options.document);
    }
    const nr::Result<std::string> text = nr::read_text(nr::path_from_utf8(options.data));
    if (!text) {
        return std::unexpected(text.error());
    }
    return nr::json::parse(*text, options.data);
}

int run_document(const Options& options) {
    const std::filesystem::path assets = nr::path_from_utf8(options.assets);
    const nr::Result<nr::json::Value> data = document_data(options, assets);
    if (!report(data)) {
        return 1;
    }
    nr::Result<nr::render::Renderer> renderer = make_renderer(options);
    if (!report(renderer)) {
        return 1;
    }
    const nr::Result<std::unique_ptr<nr::ui::Ui>> ui = nr::ui::Ui::create(
        {.assets = assets, .cooked = nr::path_from_utf8(options.cooked), .renderer = &*renderer});
    if (!report(ui)) {
        return 1;
    }
    const nr::Result<std::unique_ptr<nr::ui::Document>> document =
        (*ui)->open(options.document, *data,
                    {.width = static_cast<int32_t>(options.size.width),
                     .height = static_cast<int32_t>(options.size.height),
                     .scale = nr::ui::scale_for(options.size.height)});
    if (!report(document)) {
        return 1;
    }
    nr::render::Frame frame;
    (*document)->draw(frame.ui);
    const nr::Result<nr::assets::Picture> picture = renderer->capture(frame, options.size);
    if (!report(picture) || !report(nr::assets::write_png(nr::path_from_utf8(options.output), *picture))) {
        return 1;
    }
    std::println("{}x{}, {}", picture->width, picture->height, renderer->gpu());
    return 0;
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
    if (!options.load_state.empty() &&
        !report(nr::load_state(world, nr::path_from_utf8(options.load_state)))) {
        return 1;
    }
    std::vector<nr::SlotCommand> commands; // of players who only look ahead
    commands.reserve(options.players);
    for (uint32_t i = 0; i < options.players; ++i) {
        const auto slot = static_cast<uint8_t>(i);
        // Where a saved player was looking.
        commands.push_back({slot, nr::quantize({.yaw = nr::yaw_of(world.players.current[slot])})});
    }
    nr::Result<nr::render::Renderer> renderer = make_renderer(options);
    if (!report(renderer)) {
        return 1;
    }
    // Every tick, as in the game: how a body moves depends on what happened before.
    game::Extractor extractor(game::loader_for(*renderer), {.assets = nr::path_from_utf8(options.assets),
                                                            .cooked = nr::path_from_utf8(options.cooked)});
    if (!report(extractor.capture(world))) {
        return 1;
    }
    game::Bots bots;
    for (uint64_t i = 0; i < options.tick; ++i) {
        for (nr::SlotCommand& command : commands) {
            if (options.bots) {
                command.command = bots.command(world, command.slot, command.slot == 0);
            }
        }
        game::tick(world, commands);
        for (const nr::Event<game::PlayerPlaced>& placed : nr::events<game::PlayerPlaced>(world)) {
            commands[placed.data.slot].command = nr::quantize({.yaw = placed.data.yaw});
        }
        if (!report(extractor.capture(world))) {
            return 1;
        }
    }

    nr::Result<std::vector<nr::render::View>> views = choose_views(options, world, extractor, commands);
    if (!report(views)) {
        return 1;
    }
    const nr::Result<std::unique_ptr<nr::ui::Ui>> ui =
        nr::ui::Ui::create({.assets = nr::path_from_utf8(options.assets),
                            .cooked = nr::path_from_utf8(options.cooked),
                            .renderer = &*renderer});
    if (!report(ui)) {
        return 1;
    }
    nr::render::Frame frame;
    frame.views = std::move(*views);
    frame.quality = extractor.quality(frame.views.size());
    extractor.extract(1.f, frame);
    if (options.physics) {
        game::add_colliders(world, frame);
        if (frame.lines.empty()) {
            std::println(stderr, "error: nothing has a collider at tick {}{}", world.tick,
                         world.tick == 0 ? "; bodies are created by the first tick, so use --tick 1 or more"
                                         : "");
            return 1;
        }
    }
    if (options.nav && !report(game::add_walking_mesh(world, frame))) {
        return 1;
    }
    if (options.players > 0) {
        nr::Result<game::Hud> hud = game::Hud::open(**ui);
        if (!report(hud)) {
            return 1;
        }
        hud->draw(world, frame.views, options.size, frame.ui);
    }
    const nr::Result<nr::assets::Picture> picture = renderer->capture(frame, options.size);
    if (!report(picture) || !report(nr::assets::write_png(nr::path_from_utf8(options.output), *picture))) {
        return 1;
    }
    std::println("tick {}, {}x{}, {}", world.tick, picture->width, picture->height, renderer->gpu());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    nr::handle_crashes();
    nr::log::init({.console_level = nr::log::Level::Warn, .jsonl_path = {}});
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    const std::optional<Options> options = parse_options(args);
    const int code = !options                     ? kUsageError
                     : options->check_documents   ? check_documents(*options)
                     : !options->document.empty() ? run_document(*options)
                                                  : run(*options);
    nr::log::shutdown();
    return code;
}
