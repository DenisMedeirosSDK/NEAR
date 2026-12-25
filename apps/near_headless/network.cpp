#include "network.h"

#include "core/file.h"
#include "core/jobs.h"
#include "core/log.h"
#include "core/math.h"
#include "core/time.h"
#include "game/net/prediction.h"
#include "game/sim/bot.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "net/client.h"
#include "net/data_hash.h"
#include "net/discovery.h"
#include "net/host.h"
#include "net/loopback.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/components.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

constexpr size_t kKept = 1200; // ticks of the host

// What was true on the host, to compare with later.
struct Truth {
    std::string events;
    std::unordered_map<nr::Entity, nr::Vec3> places; // looked up, never iterated
};

struct Guest {
    explicit Guest(nr::JobSystem& jobs, nr::Assets& assets)
        : world(game::make_schema())
        , prediction(jobs, assets) {
        nr::physics::attach(world, jobs);
        world.assets = &assets;
    }

    nr::World world;
    game::Prediction prediction;
    std::unique_ptr<nr::net::Client> client;
    game::Bots bots;
    uint64_t joined = 0; // tick of the host
    uint64_t behind = 0; // summed over the calls
    uint64_t calls = 0;
    uint64_t events = 0;
    uint64_t wrong = 0;        // ticks whose events are not the host's
    std::vector<float> errors; // meters, of each thing that moves in each tick
    std::vector<double> times; // milliseconds that each tick of the client took
    float largest_error = 0.f;
    std::string where = "nothing moved"; // it was
};

// The events of the World, without the tick and the order in it: they are others when a client shows two
// ticks at once.
std::string what_happened(const nr::World& world) {
    const std::string lines = nr::write_events(world);
    std::string out;
    for (size_t begin = 0; begin < lines.size();) {
        const size_t end = lines.find('\n', begin) + 1;
        const size_t type = lines.find("\"type\"", begin);
        out += lines.substr(type, end - type);
        begin = end;
    }
    return out;
}

// The client went `ticks` forward, and the first of them is truths[first].
void compare(Guest& guest, const std::deque<Truth>& truths, size_t first, size_t ticks) {
    const std::string seen = what_happened(guest.world);
    std::string expected;
    for (size_t i = first; i < first + ticks; ++i) {
        expected += truths[i].events;
    }
    guest.events += static_cast<uint64_t>(std::ranges::count(seen, '\n'));
    guest.wrong += seen == expected ? 0 : 1;
    const Truth& truth = truths[first + ticks - 1];
    const Truth& before = truths[first + ticks - 2];
    for (const auto [entity, transform] : guest.world.registry.view<nr::Transform>().each()) {
        const auto* player = guest.world.registry.try_get<game::PlayerControlled>(entity);
        if (player != nullptr && ((guest.client->slots() >> player->slot) & 1u) != 0) {
            continue; // the prediction moves it
        }
        const auto there = truth.places.find(entity);
        const auto was = before.places.find(entity);
        if (there == truth.places.end() || was == before.places.end() || there->second == was->second) {
            continue; // what does not move is easy
        }
        const float error = glm::distance(transform.position, there->second);
        guest.errors.push_back(error);
        if (error > guest.largest_error) {
            guest.largest_error = error;
            guest.where = std::format("{}, tick {}", guest.world.name_of(entity), guest.world.tick);
        }
    }
}

Truth truth_of(const nr::World& world) {
    Truth truth{.events = what_happened(world), .places = {}};
    for (const auto [entity, transform] : world.registry.view<nr::Transform>().each()) {
        truth.places.emplace(entity, transform.position);
    }
    return truth;
}

} // namespace

int run_network(const NetworkOptions& options) {
    const nr::Result<std::string> scene = nr::read_text(nr::path_from_utf8(options.scene));
    if (!scene) {
        std::println(stderr, "error: {}", scene.error().to_string());
        return 1;
    }
    nr::JobSystem jobs(nr::JobSystem::default_worker_count());
    nr::physics::initialize();
    nr::Assets assets(nr::path_from_utf8(options.assets));
    nr::World world(game::make_schema(), options.seed);
    nr::physics::attach(world, jobs);
    world.assets = &assets;
    if (const nr::Result<void> loaded = nr::load_scene_text(world, *scene, options.scene); !loaded) {
        std::println(stderr, "error: {}", loaded.error().to_string());
        return 1;
    }

    nr::net::Loopback network({.delay_s = options.delay_ms / 1000.0,
                               .jitter_s = options.jitter_ms / 1000.0,
                               .loss = static_cast<float>(options.loss_percent / 100.0)},
                              options.seed);
    nr::net::Host host(network.host(), {});
    std::vector<std::unique_ptr<Guest>> guests;
    for (uint64_t i = 0; i < options.clients; ++i) {
        guests.push_back(std::make_unique<Guest>(jobs, assets));
        guests.back()->client = std::make_unique<nr::net::Client>(network.join(), nr::net::Client::Desc{});
    }
    const auto here = static_cast<uint8_t>(options.host_players);
    const uint32_t open = ((1u << nr::kMaxPlayers) - 1u) & ~((1u << here) - 1u);
    game::Bots bots;
    std::deque<Truth> truths;
    std::vector<nr::SlotCommand> commands;
    std::vector<nr::PlayerCommand> wanted;
    std::vector<double> host_times;
    host_times.reserve(options.ticks);
    for (uint64_t i = 1; i <= options.ticks; ++i) {
        const double now = static_cast<double>(i) / nr::kTickRate;
        const nr::Stopwatch receiving;
        host.update(now, world, open);
        double hosting = receiving.milliseconds();
        commands.clear();
        for (uint8_t slot = 0; slot < here; ++slot) {
            commands.push_back({slot, bots.command(world, slot, slot == 0)});
        }
        host.commands(commands);
        nr::log::set_tick(world.tick + 1);
        game::tick(world, commands);
        const nr::Stopwatch sending;
        host.after_tick(world);
        hosting += sending.milliseconds();
        host_times.push_back(hosting);
        truths.push_back(truth_of(world));
        for (const std::unique_ptr<Guest>& guest : guests) {
            nr::net::Client& client = *guest->client;
            client.update(now, guest->world);
            if (client.joined()) {
                guest->joined = guest->joined == 0 ? world.tick : guest->joined;
                wanted.clear();
                for (uint32_t left = client.slots(); left != 0; left &= left - 1) {
                    wanted.push_back(guest->bots.command(
                        guest->world, static_cast<uint8_t>(std::countr_zero(left)), false));
                }
                client.send(wanted);
                const uint64_t last = guest->world.tick;
                const nr::Stopwatch showing;
                const bool moved = client.tick(guest->world);
                const double time = showing.milliseconds();
                if (moved && world.tick - last < truths.size()) {
                    // Before the prediction, which is ahead of all that.
                    compare(*guest, truths, truths.size() - (world.tick - last), guest->world.tick - last);
                }
                const nr::Stopwatch predicting;
                const nr::Result<void> done = guest->prediction.tick(client, wanted, guest->world);
                guest->times.push_back(time + predicting.milliseconds());
                if (!done) {
                    std::println(stderr, "error: {}", done.error().to_string());
                    return 1;
                }
                guest->behind += world.tick - guest->world.tick;
                ++guest->calls;
            }
            if (client.ending() != nr::net::Ending::None) {
                std::println(stderr, "error: a client is out: {}", nr::data::write(client.ending()).text);
                return 1;
            }
        }
        if (truths.size() > kKept) {
            truths.pop_front();
        }
    }

    bool good = true;
    for (size_t i = 0; i < guests.size(); ++i) {
        Guest& guest = *guests[i];
        const auto at_host =
            std::ranges::find(host.guests(), guest.client->slots(), &nr::net::Host::Guest::slots);
        if (guest.calls == 0 || at_host == host.guests().end()) {
            std::println("client {}: did not enter", i + 1);
            good = false;
            continue;
        }
        std::ranges::sort(guest.errors);
        std::ranges::sort(guest.times);
        const float most = guest.errors.empty() ? 0.f : guest.errors[guest.errors.size() * 99 / 100];
        const double seconds = static_cast<double>(guest.calls) / nr::kTickRate;
        const double behind = static_cast<double>(guest.behind) / static_cast<double>(guest.calls);
        const game::Prediction::Counts& own = guest.prediction.counts();
        const nr::net::Playback::Counts& counts = guest.client->playback().counts();
        std::println(
            "client {}: slots {:#x}, {:.1f} KB/s, {:.0f} ms behind the host, {} waits and {} extra ticks "
            "of {}, 99% of what moves within {:.3f} m of its place, the worst {:.3f} m ({}), {} events, {} "
            "ticks with other events\n  its own player was corrected {} times in {} ticks, by up to {:.3f} "
            "m; "
            "each tick took {:.2f} ms, 99% up to {:.2f} and the slowest {:.2f}",
            i + 1, guest.client->slots(), static_cast<double>(at_host->sent_bytes) / seconds / 1000.0,
            behind * 1000.0 / nr::kTickRate, counts.waits, counts.extras, counts.shown, most,
            guest.largest_error, guest.where, guest.events, guest.wrong, own.corrections, own.ticks,
            own.largest, guest.times[guest.times.size() / 2], guest.times[guest.times.size() * 99 / 100],
            guest.times.back());
        good = good && guest.wrong == 0;
    }
    std::ranges::sort(host_times);
    std::println("host: the network took {:.2f} ms per tick, 99% up to {:.2f} and the slowest {:.2f}",
                 host_times[host_times.size() / 2], host_times[host_times.size() * 99 / 100],
                 host_times.back());
    std::println("{} client(s), {} ticks, {:.0f} ms each way (+{:.0f}), {:.0f}% lost", guests.size(),
                 world.tick, options.delay_ms, options.jitter_ms, options.loss_percent);
    return good ? 0 : 1;
}

int find_games(const std::string& assets, double seconds) {
    const nr::Result<uint64_t> data = nr::net::data_hash(nr::path_from_utf8(assets));
    if (!data) {
        std::println(stderr, "error: {}", data.error().to_string());
        return 1;
    }
    nr::Result<nr::net::Finder> finder = nr::net::Finder::open({}, *data);
    if (!finder) {
        std::println(stderr, "error: {}", finder.error().to_string());
        return 1;
    }
    const nr::Stopwatch watch;
    while (watch.seconds() < seconds) {
        finder->update(watch.seconds());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (const nr::net::Finder::Found& found : finder->games()) {
        std::println("game '{}' at {}:{}, {} player(s) and room for {}{}", found.game.name, found.address,
                     found.game.port, found.game.players, found.game.room,
                     found.fits ? "" : "; it has another version, or other scenes or prefabs");
    }
    std::string here;
    for (const std::string& address : nr::net::local_addresses()) {
        here += " " + address;
    }
    std::println("{} game(s) found from this machine, which is{}", finder->games().size(), here);
    return 0;
}
