// Writes what the players would hear as a .wav and as text, without loudspeakers: what `near listen` runs.
// Contract (docs/FERRAMENTAL.md, section 4): one line per sound and then the summary on stdout, errors on
// stderr, exit code 0 only on success.

#include "assets/sound.h"
#include "audio/music.h"
#include "audio/sounds.h"
#include "core/assert.h"
#include "core/file.h"
#include "core/hash.h"
#include "core/jobs.h"
#include "core/log.h"
#include "game/present/camera.h"
#include "game/present/sounds.h"
#include "game/sim/bot.h"
#include "game/sim/match.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/replay.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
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
constexpr size_t kFramesPerTick = nr::assets::kSoundRate / nr::kTickRate;
static_assert(kFramesPerTick * nr::kTickRate == nr::assets::kSoundRate);

struct Options {
    std::string scene;
    std::string replay;
    std::string output;
    std::string load_state;
    std::string assets = "assets";
    std::string cooked = ".near/cooked";
    std::optional<uint32_t> ticks;
    uint32_t bots = 0;
};

constexpr std::string_view kUsage =
    R"(usage: near_listen (--scene FILE | --replay FILE) --output FILE.wav [options]
  --scene FILE    scene to load (JSON)
  --replay FILE   play the commands of a replay, on its scene
  --output FILE   WAV to write: what all the players hear, from one pair of loudspeakers
  --ticks N       ticks to simulate, 60 per second (default 600, or the whole replay)
  --bots K        players who play by themselves in slots 0..K-1 and start the match; without players, what is
                  heard is what the first camera of the scene hears
  --load-state FILE  a saved state of this build instead of the scene as loaded
  --assets DIR    folder with the sources (default assets)
  --cooked DIR    folder where near_cooker put the sounds (default .near/cooked))";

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
        } else if (arg == "--replay") {
            options.replay = value;
        } else if (arg == "--output") {
            options.output = value;
        } else if (arg == "--load-state") {
            options.load_state = value;
        } else if (arg == "--assets") {
            options.assets = value;
        } else if (arg == "--cooked") {
            options.cooked = value;
        } else if (arg == "--ticks" || arg == "--bots") {
            uint32_t number = 0;
            const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
            if (ec != std::errc{} || end != value.data() + value.size()) {
                std::println(stderr, "error: {} expects a whole number, got '{}'", arg, value);
                return std::nullopt;
            }
            if (arg == "--ticks") {
                options.ticks = number;
            } else {
                options.bots = number;
            }
        } else {
            std::println(stderr, "error: unknown option '{}'\n{}", arg, kUsage);
            return std::nullopt;
        }
    }
    if (options.scene.empty() == options.replay.empty() || options.output.empty()) {
        std::println(stderr, "error: --output and either --scene or --replay are required\n{}", kUsage);
        return std::nullopt;
    }
    if (!options.replay.empty() && (options.bots > 0 || !options.load_state.empty())) {
        std::println(stderr, "error: a replay already has its players and its start");
        return std::nullopt;
    }
    if (options.bots > nr::kMaxPlayers) {
        std::println(stderr, "error: --bots expects 0..{}, got {}", nr::kMaxPlayers, options.bots);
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

std::string_view side(float pan) {
    return pan < -0.1f ? "left" : pan > 0.1f ? "right" : "middle";
}

int run(const Options& options) {
    nr::Replay played;
    std::string scene_path = options.scene;
    std::filesystem::path state = nr::path_from_utf8(options.load_state);
    if (!options.replay.empty()) {
        const nr::Result<std::string> text = nr::read_text(nr::path_from_utf8(options.replay));
        if (!report(text)) {
            return 1;
        }
        nr::Result<nr::Replay> replay = nr::read_replay(*text, options.replay);
        if (!report(replay)) {
            return 1;
        }
        played = std::move(*replay);
        scene_path = played.scene;
        if (!played.state.empty()) {
            state = nr::path_from_utf8(options.replay).parent_path() / nr::path_from_utf8(played.state);
        }
    }
    const nr::Result<std::string> scene = nr::read_text(nr::path_from_utf8(scene_path));
    if (!report(scene)) {
        return 1;
    }
    if (!options.replay.empty() && nr::hash_string(*scene) != played.scene_hash) {
        std::println(stderr, "warning: {} changed since the replay was recorded", scene_path);
    }
    // Before the World, which uses it until it is gone.
    nr::JobSystem jobs(nr::JobSystem::default_worker_count());
    nr::physics::initialize();
    nr::World world(game::make_schema(), played.seed);
    nr::physics::attach(world, jobs);
    nr::Assets assets(nr::path_from_utf8(options.assets));
    world.assets = &assets;
    if (!report(nr::load_scene_text(world, *scene, scene_path)) ||
        (!state.empty() && !report(nr::load_state(world, state)))) {
        return 1;
    }

    nr::audio::Music music(nr::path_from_utf8(options.cooked)); // read below, not in the background
    nr::audio::Sounds sounds(&music);
    nr::Result<game::SoundPlayer> player = game::SoundPlayer::load(
        sounds, music,
        {.assets = nr::path_from_utf8(options.assets), .cooked = nr::path_from_utf8(options.cooked)});
    if (!report(player)) {
        return 1;
    }
    const size_t ticks = options.ticks.value_or(options.replay.empty() ? 600 : UINT32_MAX);
    const size_t last = options.replay.empty() ? ticks : std::min(ticks, played.ticks.size());
    nr::assets::Sound recorded{.channels = 2, .samples = {}};
    recorded.samples.reserve(last * kFramesPerTick * 2);
    std::vector<float> block(kFramesPerTick * 2);
    std::vector<nr::SlotCommand> commands;
    std::vector<game::PlayerLook> looks;
    std::vector<game::Ear> ears;
    std::vector<game::Heard> heard;
    std::vector<game::NamedCamera> cameras;
    std::string playing;
    game::Bots bots;
    size_t count = 0;
    float peak = 0.f;
    for (size_t i = 0; i < last; ++i) {
        commands.clear();
        if (!options.replay.empty()) {
            commands = played.ticks[i].commands;
        }
        for (uint32_t bot = 0; bot < options.bots; ++bot) {
            const auto slot = static_cast<uint8_t>(bot);
            commands.push_back({slot, bots.command(world, slot, slot == 0)});
        }
        game::tick(world, commands);

        looks.clear();
        for (const nr::SlotCommand& command : commands) {
            looks.push_back({.slot = command.slot, .yaw = nr::yaw_of(command.command)});
        }
        game::player_ears(world, looks, ears);
        if (ears.empty()) {
            game::scene_cameras(world, cameras);
            ears.push_back(game::camera_ear(game::default_camera(cameras)));
        }
        game::hear(world, player->book(), ears, heard);
        player->play(heard);
        for (const game::Heard& one : heard) {
            std::println("tick {:>6}  {:<14}  slot {}  volume {:.2f}  {:<6} {:+.2f}  pitch {:.2f}  {}",
                         world.tick, one.event, one.slot, one.gain, side(one.pan), one.pan, one.pitch,
                         one.cue->sound);
        }
        count += heard.size();
        const game::MusicCue& cue = game::music_of(world, player->book());
        player->play(cue);
        if (cue.music != playing) {
            playing = cue.music;
            std::println("tick {:>6}  {:<14}  volume {:.2f}  {}", world.tick, "music", cue.gain,
                         playing.empty() ? "silence" : playing);
        }
        music.fill();
        sounds.render(block);
        for (const float sample : block) {
            peak = std::max(peak, std::abs(sample));
            recorded.samples.push_back(static_cast<int16_t>(std::lround(sample * 32767.f)));
        }
    }
    const std::vector<std::byte> file = nr::assets::encode_wav(recorded);
    if (!report(nr::write_atomic(nr::path_from_utf8(options.output), file))) {
        return 1;
    }
    std::println("tick {}, {} sounds in {:.1f} s, peak {:.2f}, hash {:016x}", world.tick, count,
                 static_cast<double>(last) / nr::kTickRate, peak, nr::hash_bytes(file));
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
