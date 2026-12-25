// The game with a window: what `near run` opens. The simulation runs in fixed ticks paced by real time.
// Contract (docs/FERRAMENTAL.md,
// section 4): errors on stderr, exit code 0 only on success.

#include "audio/music.h"
#include "audio/output.h"
#include "audio/sounds.h"
#include "core/assert.h"
#include "core/file.h"
#include "core/hash.h"
#include "core/jobs.h"
#include "core/log.h"
#include "core/profile.h"
#include "core/time.h"
#include "data/serialize.h"
#include "game/config/settings.h"
#include "game/flow/flow.h"
#include "game/input/controls.h"
#include "game/input/players.h"
#include "game/net/online.h"
#include "game/present/camera.h"
#include "game/present/changes.h"
#include "game/present/debug.h"
#include "game/present/extract.h"
#include "game/present/hud.h"
#include "game/present/report.h"
#include "game/present/sounds.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "net/data_hash.h"
#include "net/discovery.h"
#include "net/enet.h"
#include "physics/physics.h"
#include "platform/platform.h"
#include "render/renderer.h"
#include "sim/assets.h"
#include "sim/recorder.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "ui/ui.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

constexpr int kUsageError = 2;
constexpr uint64_t kSeed = 1;
constexpr double kNoticeSeconds = 4.0;
constexpr double kWatchSeconds = 0.1;
constexpr uint32_t kReportKey = 1u << 7; // F8

// A key that the program presses by itself, once the menus are at that screen.
struct Press {
    game::Screen screen = game::Screen::Title;
    nr::input::Key key = nr::input::Key::Enter;
};

struct Options {
    std::string scene = "assets/scenes/arena.json";
    std::string assets = "assets";
    std::string cooked = ".near/cooked";
    std::string video_driver;
    std::string cache;
    std::string reports;
    std::string load_state;
    std::string watch;
    std::string settings;
    uint8_t bots = 0;
    bool play = false;
    bool report = false;
    std::optional<game::Endpoint> host;
    std::optional<game::Endpoint> join;
    std::optional<uint64_t> matches;
    std::optional<uint64_t> frames;
    std::optional<uint64_t> threads;
    std::optional<uint64_t> fps;
    bool debug = false;
    bool profile = false;
    nr::platform::Extent size{.width = 1280, .height = 720};
    bool hidden = false;
    bool render = true;
    bool mute = false;
    std::vector<Press> press;
    std::string lan;
};

constexpr std::string_view kUsage = R"(usage: near_game [options]
  --scene FILE    scene to load (default assets/scenes/arena.json)
  --assets DIR    folder that the paths of prefabs are relative to (default assets)
  --cooked DIR    folder where near_cooker put the models (default .near/cooked)
  --size WxH      window size (default 1280x720)
  --host [ADDRESS:]PORT  others may join from their machines; straight to the match, which starts with two
  --join ADDRESS[:PORT]  play in the game that another machine hosts; its bots here are those of --bots
  --matches N     quit after the result of N matches; for tests
  --frames N      quit after N frames; for tests (default: when the window closes)
  --fps N         frames per second at most (default: the display's refresh rate)
  --debug         start with the debug panel open (F1 opens and closes it)
  --profile       let Tracy connect, from this machine only
  --threads N     worker threads besides the main one (default: 7, or fewer on a small CPU)
  --video-driver NAME  SDL video driver, such as offscreen, which needs no display
  --cache DIR     folder for what is faster to reuse, such as compiled pipelines (default: none)
  --play          straight to the match, without the menu before it
  --bots K        players who play by themselves, in the last K of the 4 slots (0..4)
  --settings FILE where the options menu keeps what was chosen (default: nowhere)
  --load-state FILE  continue from a saved state of this build instead of the scene as loaded
  --reports DIR   folder where F8 and crashes write what is needed to see a problem again (default: none)
  --watch FILE    reload what this file says that changed; near run writes it (game/present/changes.h)
  --report        write a report at the end, as F8 does; for tests
  --hidden        do not show the window
  --press SCREEN:KEY,...  keys pressed one after another, each when its screen is there, such as
                  title:down,title:enter; for tests
  --lan ADDRESS   where the menus host, of this machine's addresses (default: all of them)
  --mute          no sound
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

// "title:down,title:enter", with the names in game/flow/flow.h and engine/input/devices.h.
std::optional<std::vector<Press>> parse_press(std::string_view text) {
    std::vector<Press> all;
    const auto read = [](std::string_view name, auto& value) {
        for (const auto& known : nr::reflect::enum_info<std::remove_reference_t<decltype(value)>>().values) {
            if (nr::reflect::snake_case(known.name) == name) {
                value = known.value;
                return true;
            }
        }
        return false;
    };
    for (const auto part : std::views::split(text, ',')) {
        const std::string_view one(part);
        const size_t colon = one.find(':');
        Press press;
        if (colon == std::string_view::npos || !read(one.substr(0, colon), press.screen) ||
            !read(one.substr(colon + 1), press.key)) {
            return std::nullopt;
        }
        all.push_back(press);
    }
    return all;
}

std::optional<Options> parse_options(const std::vector<std::string_view>& args) {
    Options options;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "--no-render") {
            options.render = false;
            continue;
        }
        if (arg == "--play") {
            options.play = true;
            continue;
        }
        if (arg == "--mute") {
            options.mute = true;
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
        if (arg == "--report") {
            options.report = true;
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
        } else if (arg == "--cooked") {
            options.cooked = value;
        } else if (arg == "--cache") {
            options.cache = value;
        } else if (arg == "--reports") {
            options.reports = value;
        } else if (arg == "--load-state") {
            options.load_state = value;
        } else if (arg == "--watch") {
            options.watch = value;
        } else if (arg == "--settings") {
            options.settings = value;
        } else if (arg == "--bots") {
            const std::optional<uint64_t> number = parse_number(value);
            if (!number || *number > game::kMaxLocalPlayers) {
                std::println(stderr, "error: --bots expects 0..{}, got '{}'", game::kMaxLocalPlayers, value);
                return std::nullopt;
            }
            options.bots = static_cast<uint8_t>(*number);
        } else if (arg == "--host" || arg == "--join") {
            nr::Result<game::Endpoint> endpoint = game::read_endpoint(value);
            if (!endpoint) {
                std::println(stderr, "error: {}: {}", arg, endpoint.error().to_string());
                return std::nullopt;
            }
            (arg == "--host" ? options.host : options.join) = std::move(*endpoint);
        } else if (arg == "--press") {
            std::optional<std::vector<Press>> press = parse_press(value);
            if (!press) {
                std::println(stderr, "error: --press expects SCREEN:KEY,... such as title:down, got '{}'",
                             value);
                return std::nullopt;
            }
            options.press = std::move(*press);
        } else if (arg == "--lan") {
            options.lan = value;
        } else if (arg == "--video-driver") {
            options.video_driver = value;
        } else if (arg == "--size") {
            const std::optional<nr::platform::Extent> size = parse_size(value);
            if (!size) {
                std::println(stderr, "error: --size expects WIDTHxHEIGHT, each 1..16384, got '{}'", value);
                return std::nullopt;
            }
            options.size = *size;
        } else if (arg == "--frames" || arg == "--threads" || arg == "--fps" || arg == "--matches") {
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
             : arg == "--matches" ? options.matches
                                  : options.fps) = number;
        } else {
            std::println(stderr, "error: unknown option '{}'\n{}", arg, kUsage);
            return std::nullopt;
        }
    }
    if (options.report && options.reports.empty()) {
        std::println(stderr, "error: --report needs --reports");
        return std::nullopt;
    }
    if (options.host && options.join) {
        std::println(stderr, "error: --host and --join: a game is either from here or from there");
        return std::nullopt;
    }
    if (options.join && !options.load_state.empty()) {
        std::println(stderr, "error: --load-state is for who hosts");
        return std::nullopt;
    }
    if (options.join && options.join->address.empty()) {
        std::println(stderr, "error: --join needs the address of who hosts, such as 192.168.0.10");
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

// From near.py, which knows what was built; empty when the game is opened directly.
std::string environment(const char* name) {
    const char* value = std::getenv(name); // NOLINT(concurrency-mt-unsafe): nothing here changes it
    return value != nullptr ? value : "";
}

nr::json::Value describe(const Options& options, const game::LocalPlayers& players, uint32_t bot_slots,
                         std::string_view gpu, std::string_view network) {
    nr::json::Value info = nr::json::Value::object();
    info.add("commit", nr::json::Value::from_string(environment("NEAR_COMMIT")));
    info.add("preset", nr::json::Value::from_string(environment("NEAR_PRESET")));
    info.add("gpu", nr::json::Value::from_string(std::string(gpu)));
    info.add("window",
             nr::json::Value::from_string(std::format("{}x{}", options.size.width, options.size.height)));
    nr::json::Value slots = nr::json::Value::object();
    for (const game::LocalPlayer& player : players.players()) {
        slots.add(std::format("{}", player.slot),
                  nr::json::Value::from_string(!player.device        ? "disconnected gamepad"
                                               : *player.device == 0 ? "keyboard and mouse"
                                                                     : "gamepad"));
    }
    for (; bot_slots != 0; bot_slots &= bot_slots - 1) {
        slots.add(std::format("{}", std::countr_zero(bot_slots)), nr::json::Value::from_string("bot"));
    }
    info.add("players", std::move(slots));
    info.add("network", nr::json::Value::from_string(std::string(network)));
    return info;
}

// While it lives, a crash leaves a report.
class CrashReports {
public:
    explicit CrashReports(std::function<void(const std::string&)> write) { nr::on_crash(std::move(write)); }

    ~CrashReports() { nr::on_crash({}); }

    CrashReports(const CrashReports&) = delete;
    CrashReports& operator=(const CrashReports&) = delete;
};

// A game from its first tick. A changed scene starts another one.
struct Session {
    Session(const Options& options, nr::JobSystem& jobs, nr::Replay start)
        : assets(nr::path_from_utf8(options.assets))
        , world(game::make_schema(), kSeed)
        , recorder(std::move(start)) {
        nr::physics::attach(world, jobs);
        world.assets = &assets;
    }

    nr::Assets assets;
    nr::World world;
    nr::Recorder recorder;
    nr::Snapshot start_state; // when it does not start from the scene
};

// `load_state` may be empty.
nr::Result<std::unique_ptr<Session>> start_session(const Options& options, nr::JobSystem& jobs,
                                                   const std::string& load_state) {
    nr::Result<std::string> scene = nr::read_text(nr::path_from_utf8(options.scene));
    if (!scene) {
        return std::unexpected(std::move(scene).error());
    }
    nr::Replay start{options.scene, nr::hash_string(*scene), kSeed, {}};
    if (!load_state.empty()) {
        start.state = game::kStartState;
    }
    auto session = std::make_unique<Session>(options, jobs, std::move(start));
    if (nr::Result<void> loaded = nr::load_scene_text(session->world, *scene, options.scene); !loaded) {
        return std::unexpected(std::move(loaded).error());
    }
    if (!load_state.empty()) {
        if (nr::Result<void> loaded = nr::load_state(session->world, nr::path_from_utf8(load_state));
            !loaded) {
            return std::unexpected(std::move(loaded).error());
        }
        session->world.save(session->start_state);
    }
    return session;
}

nr::Result<game::Controls> load_controls(const Options& options) {
    const std::filesystem::path path =
        nr::path_from_utf8(options.assets) / nr::path_from_utf8(game::kControlsPath);
    const nr::Result<std::string> text = nr::read_text(path);
    if (!text) {
        return std::unexpected(text.error());
    }
    return game::read_controls(*text, nr::path_to_utf8(path));
}

nr::Result<void> reload_shader(nr::render::Renderer& renderer, const std::filesystem::path& folder,
                               const std::string& name) {
    const nr::Result<std::vector<std::byte>> bytes =
        nr::read_bytes(folder / nr::path_from_utf8(name + ".spv"));
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    std::vector<uint32_t> words(bytes->size() / sizeof(uint32_t));
    std::memcpy(words.data(), bytes->data(), words.size() * sizeof(uint32_t));
    return renderer.replace_shader(name, words);
}

// The game over the network, and what finds others in it.
struct Connection {
    std::unique_ptr<game::Online> online;
    std::optional<nr::net::Beacon> beacon; // of who hosts
    nr::net::Announcement announcement;

    // Once per frame, what is said to who looks for a game: the players in it, and for how many more there is
    // room.
    void announce(uint32_t players, uint32_t room) {
        if (beacon) {
            announcement.players = static_cast<uint8_t>(std::popcount(players));
            announcement.room = static_cast<uint8_t>(std::popcount(room));
            beacon->update(announcement);
        }
    }

    void close() {
        beacon.reset();
        online.reset();
    }
};

nr::Result<Connection> host_game(const Options& options, const game::Endpoint& at, bool any_port) {
    const nr::Result<uint64_t> data = nr::net::data_hash(nr::path_from_utf8(options.assets));
    if (!data) {
        return std::unexpected(data.error());
    }
    nr::Result<std::unique_ptr<nr::net::Enet>> transport =
        nr::net::Enet::host({.address = at.address, .port = at.port});
    if (!transport && any_port) { // such as with another game open on this machine: the list says the port
        transport = nr::net::Enet::host({.address = at.address, .port = 0});
    }
    if (!transport) {
        return std::unexpected(std::move(transport).error());
    }
    Connection connection;
    connection.announcement = {.name = nr::net::machine_name(), .port = (*transport)->port(), .data = *data};
    nr::log::info("net", "others can join at port {}", connection.announcement.port);
    connection.online = game::Online::host(std::move(*transport), *data);
    if (nr::Result<nr::net::Beacon> beacon = nr::net::Beacon::open({.address = at.address})) {
        connection.beacon = std::move(*beacon);
    } else {
        nr::log::warn("net", "{}", beacon.error().to_string());
    }
    return connection;
}

nr::Result<Connection> join_game(const Options& options, const game::Endpoint& at, size_t players,
                                 nr::JobSystem& jobs, nr::Assets& assets) {
    const nr::Result<uint64_t> data = nr::net::data_hash(nr::path_from_utf8(options.assets));
    if (!data) {
        return std::unexpected(data.error());
    }
    nr::Result<std::unique_ptr<nr::net::Enet>> transport =
        nr::net::Enet::join({.address = at.address, .port = at.port});
    if (!transport) {
        return std::unexpected(std::move(transport).error());
    }
    Connection connection;
    connection.online =
        game::Online::join(std::move(*transport), *data, static_cast<uint8_t>(players), jobs, assets);
    return connection;
}

// Looks for the games of others while their list is on the screen.
class Search {
public:
    explicit Search(std::string assets)
        : assets_(std::move(assets)) {}

    void update(bool wanted, double seconds) {
        if (!wanted) {
            finder_.reset();
            open_ = false;
            return;
        }
        if (!open_) {
            open_ = true;
            const std::vector<std::string> own = nr::net::local_addresses();
            address_ = own.empty() ? std::string() : own.front();
            const nr::Result<uint64_t> data = nr::net::data_hash(nr::path_from_utf8(assets_));
            nr::Result<nr::net::Finder> finder =
                data ? nr::net::Finder::open({}, *data) : std::unexpected(data.error());
            if (finder) {
                finder_ = std::move(*finder);
            } else {
                nr::log::warn("net", "{}", finder.error().to_string());
            }
        }
        if (finder_) {
            finder_->update(seconds);
        }
    }

    std::vector<game::Network::Game> games() const {
        std::vector<game::Network::Game> games;
        if (finder_) {
            for (const nr::net::Finder::Found& found : finder_->games()) {
                games.push_back({.name = found.game.name,
                                 .address = found.address,
                                 .port = found.game.port,
                                 .players = found.game.players,
                                 .room = found.game.room});
            }
        }
        return games;
    }

    // Of this machine, as it was the last time that somebody looked.
    const std::string& address() const { return address_; }

private:
    std::string assets_;
    std::optional<nr::net::Finder> finder_;
    std::string address_;
    bool open_ = false;
};

// With the players in it, instead of a menu in front of the scene.
bool shows_match(game::Screen screen) {
    return screen == game::Screen::Playing || screen == game::Screen::Paused ||
           screen == game::Screen::PauseOptions || screen == game::Screen::Results;
}

std::string_view reason(nr::net::Ending ending) {
    switch (ending) {
    case nr::net::Ending::Unreachable:
        return "nobody answered at that address";
    case nr::net::Ending::OtherVersion:
        return "the two machines have different versions of the game";
    case nr::net::Ending::OtherData:
        return "the two machines have different scenes or prefabs";
    case nr::net::Ending::Full:
        return "there is no room left in that game";
    case nr::net::Ending::Misunderstood:
        return "the two machines did not understand each other";
    case nr::net::Ending::Lost:
        return "the host closed the game, or its connection was lost";
    case nr::net::Ending::None:
        break;
    }
    return "";
}

// "player_1 won; points 60 12".
std::string result_of(const nr::World& world, nr::Entity winner) {
    std::string text = std::format("{} won; points", world.name_of(winner));
    for (const nr::Entity player : game::players_by_slot(world)) {
        if (player != nr::kNoEntity) {
            text += std::format(" {}", world.registry.get<game::Score>(player).points);
        }
    }
    return text;
}

int run(const Options& options) {
    // Before the World, which uses it until it is gone.
    nr::JobSystem jobs(options.threads ? static_cast<uint32_t>(std::min<uint64_t>(*options.threads, 255))
                                       : nr::JobSystem::default_worker_count());
    nr::physics::initialize();
    nr::Result<std::unique_ptr<Session>> started = start_session(options, jobs, options.load_state);
    if (!report(started)) {
        return 1;
    }
    std::unique_ptr<Session> session = std::move(*started);
    nr::Result<game::Controls> controls = load_controls(options);
    if (!report(controls)) {
        return 1;
    }
    game::LocalPlayers players(std::move(*controls));
    game::Settings settings;
    if (!options.settings.empty()) {
        // Not worth refusing to play.
        if (const nr::Result<game::Settings> loaded =
                game::load_settings(nr::path_from_utf8(options.settings))) {
            settings = *loaded;
        } else {
            nr::log::warn("game", "the options are the default ones: {}", loaded.error().to_string());
        }
    }
    const bool straight = options.play || options.host || options.join || !options.load_state.empty() ||
                          game::find_match(session->world) == nullptr;
    game::Flow flow(straight ? game::Screen::Playing : game::Screen::Title, options.bots, settings);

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
        renderer ? game::loader_for(*renderer) : game::Loader{},
        {.assets = nr::path_from_utf8(options.assets), .cooked = nr::path_from_utf8(options.cooked)});
    std::unique_ptr<nr::ui::Ui> ui; // with the renderer only
    std::optional<game::Hud> hud;
    if (renderer) {
        nr::Result<std::unique_ptr<nr::ui::Ui>> created =
            nr::ui::Ui::create({.assets = nr::path_from_utf8(options.assets),
                                .cooked = nr::path_from_utf8(options.cooked),
                                .renderer = &*renderer});
        if (!report(created)) {
            return 1;
        }
        ui = std::move(*created);
        nr::Result<game::Hud> opened = game::Hud::open(*ui);
        if (!report(opened)) {
            return 1;
        }
        hud = std::move(*opened);
        if (!report(hud->open_menu(flow.describe(session->world, players)))) {
            return 1;
        }
    }
    nr::render::Frame frame;
    std::vector<game::PlayerLook> looks;
    std::vector<nr::render::View> scene_view; // until somebody plays
    if (renderer) {
        if (!report(extractor.capture(session->world))) {
            return 1;
        }
        const nr::Result<nr::render::Camera> camera = extractor.camera();
        if (!report(camera)) {
            return 1;
        }
        scene_view = {{.camera = *camera}};
    }
    nr::audio::Music music(nr::path_from_utf8(options.cooked));
    nr::audio::Sounds sounds(&music);
    nr::Result<game::SoundPlayer> sound_player = game::SoundPlayer::load(
        sounds, music,
        {.assets = nr::path_from_utf8(options.assets), .cooked = nr::path_from_utf8(options.cooked)});
    if (!report(sound_player)) {
        return 1;
    }
    std::unique_ptr<nr::audio::Output> loudspeaker; // none: the game goes on in silence
    if (!options.mute) {
        if (nr::Result<std::unique_ptr<nr::audio::Output>> opened = nr::audio::Output::open(sounds)) {
            loudspeaker = std::move(*opened);
            music.read_in_background();
            nr::log::info("audio", "playing on '{}'", loudspeaker->name());
        } else {
            nr::log::warn("audio", "no sound: {}", opened.error().to_string());
        }
    }
    std::vector<game::Ear> ears;
    std::vector<game::Heard> heard;
    std::vector<game::NamedCamera> cameras;
    const auto play_sounds = [&](const nr::World& world) {
        if (!loudspeaker) {
            return;
        }
        game::player_ears(world, looks, ears);
        if (ears.empty()) {
            game::scene_cameras(world, cameras);
            ears.push_back(game::camera_ear(game::default_camera(cameras)));
        }
        game::hear(world, sound_player->book(), ears, heard);
        sound_player->play(heard);
        sound_player->play(game::music_of(world, sound_player->book()));
    };
    const double frame_seconds_wanted =
        1.0 / (options.fps ? static_cast<double>(*options.fps) : window->refresh_rate());

    // After the session, which it uses while it lives.
    Connection connection;
    const std::unique_ptr<game::Online>& online = connection.online;
    if (options.host || options.join) {
        nr::Result<Connection> opened =
            options.host ? host_game(options, *options.host, false)
                         : join_game(options, *options.join, std::max<uint8_t>(options.bots, 1), jobs,
                                     session->assets);
        if (!report(opened)) {
            return 1;
        }
        connection = std::move(*opened);
    }
    bool by_option = online != nullptr; // and not by the menus, which say what goes wrong
    std::string refused;                // Network::problem of a game that could not even be opened
    Search search(options.assets);
    const nr::Stopwatch network_clock;
    uint32_t match_here = 0; // Online::match() of the World as it is
    uint64_t matches = 0;    // that ended
    const auto follows = [&] { return online && !online->hosts(); };

    const auto write_report = [&](const nr::World* now, const nr::assets::Picture* picture,
                                  const std::string& crash) {
        return game::write_report(nr::path_from_utf8(options.reports),
                                  {.replay = follows() ? nullptr : &session->recorder.replay(),
                                   .start_state = session->start_state.bytes,
                                   .world = now,
                                   .picture = picture,
                                   .crash = crash,
                                   .info = describe(options, players, flow.bot_slots(players),
                                                    renderer ? renderer->gpu() : std::string_view("none"),
                                                    !online           ? "none"
                                                    : online->hosts() ? "host"
                                                                      : "guest")});
    };
    const CrashReports crash_reports([&](const std::string& what) {
        if (!options.reports.empty()) {
            if (const auto folder = write_report(nullptr, nullptr, what)) {
                std::println(stderr, "report: {}", nr::path_to_utf8(*folder));
            }
        }
    });

    game::DebugPanel panel{.open = options.debug};
    nr::FixedStep step;
    nr::Stopwatch frame_clock;
    uint64_t frames = 0;
    double dropped = 0.0;
    std::vector<nr::SlotCommand> commands;
    nr::input::Devices devices;
    size_t pressed = 0; // of Options::press
    std::string notice;
    nr::Stopwatch notice_clock;

    game::Changes changes(nr::path_from_utf8(options.watch));
    nr::Stopwatch watch_clock;
    std::map<std::string, std::string> problems; // by the file that was changed
    std::vector<std::string> told;               // by near run

    const auto gather_looks = [&] {
        looks.clear();
        if (!shows_match(flow.screen())) {
            return; // those who wait are in the World already, when others are to see them
        }
        for (const game::LocalPlayer& player : players.players()) {
            looks.push_back({.slot = player.slot, .yaw = player.yaw, .pitch = player.pitch});
        }
    };
    // Another game from the scene as it is now. The one being played goes on when the scene is not valid.
    const auto restart = [&]() -> nr::Result<void> {
        nr::Result<std::unique_ptr<Session>> next = start_session(options, jobs, "");
        if (!next) {
            return std::unexpected(std::move(next).error());
        }
        if (renderer) {
            extractor.restart();
            nr::Result<void> captured = extractor.capture((*next)->world);
            nr::Result<nr::render::Camera> camera = extractor.camera();
            if (captured && camera) {
                scene_view = {{.camera = *camera}};
            } else {
                extractor.restart();
                if (nr::Result<void> back = extractor.capture(session->world); !back) {
                    return back;
                }
                return captured ? std::unexpected(std::move(camera).error()) : std::move(captured);
            }
        }
        session = std::move(*next);
        step = nr::FixedStep();
        if (online) {
            online->replaced(session->world);
        }
        return {};
    };
    // True when something in use changed.
    const auto reload = [&](const std::string& path) -> nr::Result<bool> {
        const std::filesystem::path file = nr::path_from_utf8(options.assets) / nr::path_from_utf8(path);
        std::error_code none;
        if (std::filesystem::equivalent(file, nr::path_from_utf8(options.scene), none) ||
            session->assets.uses_prefab(path)) {
            if (follows()) {
                return nr::fail("the scene is that of who hosts");
            }
            return restart().transform([] { return true; });
        }
        if (path == game::kControlsPath) {
            nr::Result<game::Controls> next = load_controls(options);
            if (!next) {
                return std::unexpected(std::move(next).error());
            }
            players.use(std::move(*next));
            return true;
        }
        const nr::Result<bool> sound = sound_player->reload(path);
        if (!sound || *sound || !renderer) {
            return sound;
        }
        // A picture may be in both.
        const nr::Result<bool> shown = hud->reload(path);
        const nr::Result<bool> drawn = shown ? extractor.reload(path) : shown;
        return drawn ? *shown || *drawn : drawn;
    };
    const auto apply = [&](const game::Change& change) {
        if (change.kind == game::Change::Kind::Clear) {
            told.clear();
            return;
        }
        if (change.kind == game::Change::Kind::Problem) {
            nr::log::warn("reload", "{}", change.what);
            told.push_back(change.what);
            return;
        }
        const bool shader = change.kind == game::Change::Kind::Shader;
        if (shader && !renderer) {
            return;
        }
        const nr::Result<bool> done =
            shader ? reload_shader(*renderer, nr::path_from_utf8(options.watch).parent_path(), change.what)
                         .transform([] { return true; })
                   : reload(change.what);
        if (!done) {
            nr::log::warn("reload", "{} was not reloaded: {}", change.what, done.error().to_string());
            problems[change.what] = done.error().to_string();
            return;
        }
        problems.erase(change.what);
        if (*done) {
            nr::log::info("reload", "{}", change.what);
            notice = "Recarregado: " + change.what;
            notice_clock.restart();
        }
    };

    while (!options.frames || frames < *options.frames) {
        NR_FRAME_MARK();
        if (!options.watch.empty() && watch_clock.seconds() >= kWatchSeconds) {
            watch_clock.restart();
            const std::vector<game::Change> changed = changes.poll();
            std::ranges::for_each(changed, apply);
            if (!changed.empty()) {
                frame_clock.restart(); // the time it took is not a slow frame
            }
        }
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
        const auto level = [](int32_t volume) {
            return static_cast<float>(volume) / static_cast<float>(game::kLoudest);
        };
        sounds.set_volumes({.master = level(flow.settings().volume),
                            .effects = level(flow.settings().effects),
                            .music = level(flow.settings().music)});
        sounds.update();
        const bool away = window->minimized();
        if (away && !online) {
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
        if (online) {
            online->update(network_clock.seconds(), session->world, flow.free_slots(players));
            if (by_option && online->ending() != nr::net::Ending::None) {
                std::println(stderr, "error: the game is over: {}", reason(online->ending()));
                return 1;
            }
            if (online->match() != match_here) {
                match_here = online->match();
                extractor.restart();
                if (renderer && !report(extractor.capture(session->world))) {
                    return 1;
                }
            }
            connection.announce(session->world.players.active, flow.free_slots(players));
            if (by_option && !online->in_game()) {
                notice = "Conectando a " + options.join->address;
                notice_clock.restart();
            }
        }
        search.update(flow.screen() == game::Screen::Network, network_clock.seconds());
        game::Network network{
            .problem = std::exchange(refused, {}), .games = search.games(), .address = search.address()};
        if (online) {
            network.side = online->hosts() ? game::Side::Host : game::Side::Guest;
            network.elsewhere = online->elsewhere();
            network.in_game = online->in_game();
            if (online->ending() != nr::net::Ending::None) {
                network.problem = nr::data::write(online->ending()).text;
            }
            if (online->hosts() && connection.announcement.port != game::kPort) {
                network.address += std::format(":{}", connection.announcement.port);
            }
        }
        flow.set_network(network);
        const uint32_t playing = players.slots();
        devices = platform->devices();
        if (pressed < options.press.size() && options.press[pressed].screen == flow.screen()) {
            // Down in one frame, and up in the next.
            const auto key = static_cast<size_t>(options.press[pressed].key);
            if (frames % 2 == 0) {
                devices.keyboard.held.set(key);
                devices.keyboard.pressed.set(key);
                ++pressed;
            }
        }
        const game::Flow::Outcome outcome =
            flow.update(devices, static_cast<float>(frame_seconds), panel.open, session->world, players);
        if (outcome.quit) {
            break;
        }
        if (outcome.settings_changed && !options.settings.empty()) {
            report(game::save_settings(nr::path_from_utf8(options.settings), flow.settings()));
        }
        if (outcome.leave_network) {
            connection.close(); // who hosts takes the game along
            by_option = false;
            match_here = 0;
        }
        if (outcome.new_session) {
            if (const nr::Result<void> restarted = restart(); !restarted) {
                nr::log::error("game", "the scene goes on as it was: {}", restarted.error().to_string());
            }
        }
        if (outcome.host || outcome.join) {
            nr::Result<Connection> opened =
                outcome.host
                    ? host_game(options, {.address = options.lan}, true)
                    : join_game(options, {.address = outcome.join->address, .port = outcome.join->port},
                                players.players().size(), jobs, session->assets);
            if (report(opened)) {
                connection = std::move(*opened);
            } else {
                refused = outcome.host ? "port" : "unreachable";
            }
        }
        nr::World& world = session->world;
        nr::Recorder& recorder = session->recorder;
        for (uint32_t left = players.slots() & ~playing; left != 0; left &= left - 1) {
            // Someone whose body was already there, such as in a loaded state, goes on looking the same way.
            const auto slot = static_cast<uint8_t>(std::countr_zero(left));
            if (const nr::Entity body = game::players_by_slot(world)[slot]; body != nr::kNoEntity) {
                players.look(slot, game::yaw_of(world.registry.get<nr::Transform>(body).rotation));
            }
        }
        window->capture_mouse(players.uses_mouse() && !panel.open && flow.screen() == game::Screen::Playing);
        gather_looks();
        const bool connecting = online && !online->in_game();
        const nr::FixedStep::Advance advance =
            flow.simulates() && !connecting ? step.advance(frame_seconds) : nr::FixedStep::Advance{};
        if (advance.dropped_seconds > 0.0) {
            dropped += advance.dropped_seconds;
            nr::log::warn("game", "frame took {:.0f} ms; the simulation slowed down and skipped {:.0f} ms",
                          frame_seconds * 1000.0, advance.dropped_seconds * 1000.0);
        }
        for (uint32_t i = 0; i < advance.ticks; ++i) {
            NR_ZONE("tick");
            flow.commands(world, players, commands);
            nr::log::set_tick(world.tick + 1);
            if (follows()) {
                if (!report(online->follow(world, commands))) {
                    return 1;
                }
            } else {
                if (online) {
                    online->add_commands(commands);
                }
                recorder.before_tick(world, commands);
                game::tick(world, commands);
                recorder.after_tick(world);
                if (online) {
                    online->after_tick(world);
                }
            }
            for (const nr::Event<game::MatchChanged>& changed : nr::events<game::MatchChanged>(world)) {
                if (changed.data.state == game::MatchState::Finished) {
                    ++matches;
                    std::println("match {}: {}", matches, result_of(world, changed.data.winner));
                }
            }
            for (const nr::Event<game::PlayerPlaced>& placed : nr::events<game::PlayerPlaced>(world)) {
                players.look(placed.data.slot, placed.data.yaw);
            }
            play_sounds(world);
            if (renderer && !report(extractor.capture(world))) {
                return 1;
            }
        }
        // Who hosts waits until the others have seen the result too, or left.
        if (options.matches && matches >= *options.matches &&
            (!online || online->guests() == 0 || flow.screen() == game::Screen::Results)) {
            break;
        }
        if (!renderer || away) {
            nr::platform::Platform::sleep(step.until_next_tick());
            continue;
        }
        NR_ZONE("render");
        // The lines are where the bodies are now, so the meshes go there too instead of in between.
        const float alpha = panel.colliders ? 1.f : static_cast<float>(step.alpha());
        extractor.extract(alpha, frame);
        gather_looks(); // again, because a tick may have turned someone
        frame.views = game::player_views(world, extractor, looks, alpha);
        const nr::platform::Extent size = window->pixel_size();
        const std::vector<nr::render::View> player_views = frame.views;
        ui->begin_frame(static_cast<float>(frame_seconds));
        frame.ui.clear();
        hud->draw(world, player_views, size, frame.ui);
        hud->draw_menu(flow.describe(world, players), size, frame.ui);
        std::vector<std::string> wrong = told;
        for (const auto& [path, problem] : problems) {
            wrong.push_back(problem);
        }
        const bool noticing = notice_clock.seconds() < kNoticeSeconds;
        hud->draw_notes(noticing ? notice : std::string(), wrong, size, frame.ui);
        if (frame.views.empty()) {
            frame.views = scene_view;
        }
        frame.quality = extractor.quality(frame.views.size());
        frame.lines.clear();
        if (panel.colliders) {
            game::add_colliders(world, frame);
        }
        panel.frame_ms[panel.next] = static_cast<float>(frame_seconds * 1000.0);
        panel.next = (panel.next + 1) % panel.frame_ms.size();
        if (panel.open) {
            renderer->begin_ui(events.mouse, size, static_cast<float>(frame_seconds));
            game::draw_debug_panel(panel, world, *renderer);
        }
        if (!report(renderer->draw(frame))) {
            return 1;
        }
        if ((events.function_keys & kReportKey) != 0) {
            if (options.reports.empty()) {
                nr::log::warn("game", "F8 needs --reports, which near run gives");
            } else {
                const nr::Result<nr::assets::Picture> picture = renderer->capture(frame, size);
                recorder.hash_last(world);
                const auto folder = write_report(&world, picture ? &*picture : nullptr, "");
                notice = folder ? "Relato gravado: " + nr::path_to_utf8(folder->filename())
                                : "Falha ao gravar o relato";
                if (report(folder)) {
                    std::println("report: {}", nr::path_to_utf8(*folder));
                }
                notice_clock.restart();
                frame_clock.restart(); // the time it took is not a slow frame
                continue;
            }
        }
        // Mailbox presentation does not wait for the display, so without a limit it would spin.
        if (const double left = frame_seconds_wanted - frame_clock.seconds(); left > 0.0) {
            nr::platform::Platform::sleep(left);
        }
    }
    if (options.report) {
        session->recorder.hash_last(session->world);
        const auto folder = write_report(&session->world, nullptr, "");
        if (!report(folder)) {
            return 1;
        }
        std::println("report: {}", nr::path_to_utf8(*folder));
    }
    std::println("{} frames, tick {}{}", frames, session->world.tick,
                 dropped > 0.0 ? std::format(", {:.0f} ms skipped", dropped * 1000.0) : std::string());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    nr::handle_crashes();
    nr::log::init({.console_level = nr::log::Level::Info, .jsonl_path = {}});
    nr::enter_project_folder();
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
