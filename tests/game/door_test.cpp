#include "core/jobs.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/replay.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

// The player walks back and forth along Z over the button, which is next to the start. The door is aside.
constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "floor": {"transform": {"position": [0, -0.5, 0]}, "rigid_body": {"motion": "static"},
              "collider": {"half_extents": [20, 0.5, 20]}},
    "door": {"prefab": "prefabs/door.json", "transform": {"position": [5, 1, 0]}, "door": {"travel_ticks": 30}},
    "button": {"prefab": "prefabs/button.json", "transform": {"position": [0, 0.05, -2]},
               "floor_button": {"door": "door"}},
    "player": {"prefab": "prefabs/player.json", "transform": {"position": [0, 0.9, 0]}}
  }
})";

struct Room {
    JobSystem jobs{1};
    World world{game::make_schema()};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};
    std::string events;

    Room() {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
        const Result<void> loaded = load_scene_text(world, kScene, "room.json");
        REQUIRE_MESSAGE(loaded, (loaded ? "" : loaded.error().to_string()));
    }

    // Walks for `ticks`: 1 forward, -1 back, 0 stands.
    void walk(int ticks, float forward) {
        const std::vector<SlotCommand> commands{{0, quantize({.move = {0.f, forward}})}};
        for (int i = 0; i < ticks; ++i) {
            game::tick(world, commands);
            events += write_events(world);
        }
    }

    const game::Door& door() { return world.registry.get<game::Door>(world.find("door")); }

    float height() { return world.registry.get<Transform>(world.find("door")).position.y; }

    std::vector<std::byte> state() const {
        Snapshot snapshot;
        world.save(snapshot);
        return snapshot.bytes;
    }
};

} // namespace

TEST_CASE("door: the button opens and closes it, through every state") {
    using game::DoorState;
    Room room;
    room.walk(10, 0.f);
    CHECK(room.door().state == DoorState::Closed);
    CHECK(room.height() == 1.f);

    room.walk(30, 1.f); // onto the button
    CHECK(room.door().state == DoorState::Opening);
    CHECK(room.height() < 1.f);
    CHECK(room.height() > -1.f);
    room.walk(40, 0.f); // standing on it does nothing more
    CHECK(room.door().state == DoorState::Open);
    CHECK(room.height() == doctest::Approx(1.f - 1.95f));
    CHECK(room.world.registry.get<game::FloorButton>(room.world.find("button")).touching == 1);

    room.walk(30, -1.f); // off, and on again
    CHECK(room.world.registry.get<game::FloorButton>(room.world.find("button")).touching == 0);
    CHECK(room.door().state == DoorState::Open);
    room.walk(30, 1.f);
    CHECK(room.door().state == DoorState::Closing);
    room.walk(40, 0.f);
    CHECK(room.door().state == DoorState::Closed);
    CHECK(room.height() == 1.f); // exactly where it was

    for (const char* state : {"opening", "open", "closing", "closed"}) {
        CHECK(room.events.contains(R"("type":"door_changed","data":{"door":"door","state":")" +
                                   std::string(state) + "\""));
    }
    CHECK(room.events.contains(R"("type":"button_pressed","data":{"button":"button"})"));
}

TEST_CASE("door: ignores the button while it moves") {
    Room room;
    room.walk(1, 0.f);
    // Steps on it twice within the 30 ticks of the travel, by being put there.
    auto& player = room.world.registry.get<Transform>(room.world.find("player"));
    const auto step = [&](float z) {
        player.position = {0.f, 0.9f, z};
        room.walk(4, 0.f);
    };
    step(-2.f);
    step(5.f);
    step(-2.f);
    CHECK(room.door().state == game::DoorState::Opening);
    room.walk(30, 0.f);
    CHECK(room.door().state == game::DoorState::Open);
}

TEST_CASE("door: its state is in snapshots, and a replay notices when it differs") {
    Room room;
    room.walk(50, 1.f);
    REQUIRE(room.door().state == game::DoorState::Opening);
    const std::vector<std::byte> saved = room.state();
    room.walk(60, 0.f);
    Room copy;
    REQUIRE(copy.world.restore(saved));
    copy.walk(60, 0.f);
    CHECK(copy.state() == room.state());

    Room recorded;
    Replay replay{"room.json", 0, 1, {}};
    Snapshot scratch;
    for (int i = 0; i < 100; ++i) {
        const std::vector<SlotCommand> commands{{0, quantize({.move = {0.f, 1.f}})}};
        game::tick(recorded.world, commands);
        replay.ticks.push_back(capture_tick(recorded.world, commands, scratch));
    }
    Room same;
    CHECK_FALSE(play_replay(same.world, game::tick, replay, 100, true));
    Room other;
    other.world.registry.get<game::Door>(other.world.find("door")).travel_ticks = 31;
    const std::optional<Divergence> divergence = play_replay(other.world, game::tick, replay, 100, true);
    REQUIRE(divergence);
    if (divergence) {
        CHECK(divergence->sections == std::vector<std::string>{"door"});
    }
}
