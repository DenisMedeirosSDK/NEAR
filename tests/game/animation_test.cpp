// How the players' bodies move: which motion each situation gives, and that nothing of it reaches the game.

#include "assets/cooked.h"
#include "assets/picture.h"
#include "core/file.h"
#include "core/jobs.h"
#include "game/present/animation.h"
#include "game/present/extract.h"
#include "game/sim/bot.h"
#include "game/sim/buttons.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "render/renderer.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/reference.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace nr;
using game::Motion;
using game::Situation;

namespace {

template <class T>
T must(Result<T> result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *std::move(result);
}

const game::Rig& player_rig() {
    static const game::Rig rig = [] {
        assets::Model model = must(assets::load_model(cooked_assets(), "models/player.glb"));
        return must(game::make_rig(std::move(model.skeleton), std::move(model.clips)));
    }();
    return rig;
}

std::vector<Mat4> places_of(const game::Animator& animator) {
    const assets::Skeleton& skeleton = player_rig().skeleton;
    std::vector<assets::JointPose> pose(skeleton.joints.size());
    std::vector<Mat4> places(pose.size());
    animator.pose(1.f, pose);
    assets::to_model(skeleton, pose, places);
    return places;
}

Vec3 place_of(const game::Animator& animator, std::string_view joint) {
    return Vec3(places_of(animator)[player_rig().skeleton.find(joint)][3]);
}

// The ground is 0.9 m below the center.
constexpr float kFloor = -0.9f;
constexpr float kAnkle = kFloor + 0.1f; // where the joint of a foot is when it stands

// Loads nothing: the poses do not need the renderer.
game::Loader nothing() {
    return {.model =
                [](std::string_view, const assets::Model& model) {
                    return Result<std::vector<render::Part>>(std::vector<render::Part>(model.parts.size()));
                },
            .texture = [](std::string_view, const assets::Texture&) { return Result<render::TextureId>(); },
            .material = [](const render::Material&) { return Result<render::MaterialId>(); },
            .replace_texture = {},
            .replace_material = {},
            .remove_model = [](std::span<const render::Part>) {}};
}

// Two players 1.5 m apart, facing each other, near the edge behind the second one.
constexpr std::string_view kSmall = R"({
  "version": 1,
  "entities": {
    "floor": {"transform": {"position": [0, -0.5, 0]}, "rigid_body": {"motion": "static"},
              "collider": {"half_extents": [8, 0.5, 8]}},
    "crown": {"prefab": "prefabs/crown.json", "transform": {"position": [4, 0.2, 0]}},
    "match": {"match": {"points_to_win": 1, "countdown_s": 1, "respawn_s": 1}},
    "start_0": {"transform": {"position": [0, 0.92, -4]},
                "player_start": {"slot": 0, "prefab": "prefabs/player.json"}},
    "start_1": {"transform": {"position": [0, 0.92, -5.5], "rotation": [0, 1, 0, 0]},
                "player_start": {"slot": 1, "prefab": "prefabs/player.json"}}
  }
})";

struct Stage {
    JobSystem jobs{1};
    World world{game::make_schema()};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};
    game::Extractor extractor{nothing(), asset_folders()};
    std::vector<SlotCommand> commands{{0, {}}, {1, {}}};
    bool watched = true;

    explicit Stage(std::string_view scene) {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
        must(load_scene_text(world, scene, "stage.json").transform([] { return true; }));
        capture();
    }

    void capture() {
        if (watched) {
            must(extractor.capture(world).transform([] { return true; }));
        }
    }

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            game::tick(world, commands);
            for (const Event<game::PlayerPlaced>& placed : nr::events<game::PlayerPlaced>(world)) {
                commands[placed.data.slot].command = quantize({.yaw = placed.data.yaw});
            }
            capture();
        }
    }

    // Whether the player gets there in so many ticks.
    bool reaches(uint8_t slot, Motion motion, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            if (extractor.motion(slot) == motion) {
                return true;
            }
            run(1);
        }
        return false;
    }

    void press(uint8_t slot, uint32_t button) {
        commands[slot].command.buttons |= button;
        run(1);
        commands[slot].command.buttons &= ~button;
    }
};

} // namespace

TEST_CASE("player animation: each thing that happens has its motion") {
    Stage stage(kSmall);
    stage.run(1);
    stage.press(0, game::kStart);
    stage.run(70); // the countdown
    CHECK(stage.extractor.motion(0) == Motion::Ground);
    CHECK_FALSE(stage.extractor.motion(2)); // nobody

    stage.press(0, game::kJump);
    CHECK(stage.extractor.motion(0) == Motion::Jump);
    CHECK(stage.extractor.motion(1) == Motion::Ground);
    stage.run(20);
    CHECK(stage.extractor.motion(0) == Motion::Jump); // the whole way: it lands where it left
    CHECK(stage.reaches(0, Motion::Ground, 60));

    // Pushed: it flies, lands on the floor or falls off it, and comes back.
    stage.press(0, game::kPush);
    CHECK(stage.extractor.motion(1) == Motion::Fall);
    CHECK(stage.extractor.motion(0) == Motion::Ground);
    CHECK(stage.reaches(1, Motion::Ground, 300));

    // The crown for a second wins.
    stage.world.registry.get<game::Crown>(stage.world.find("crown")).holder = stage.world.find("player_0");
    CHECK(stage.reaches(0, Motion::Win, 90));
    CHECK(stage.extractor.motion(1) != Motion::Win);
}

TEST_CASE("player animation: a push is seen once, even when the tick it began in was not") {
    const game::Rig& rig = player_rig();
    game::Animator still(rig);
    game::Animator pushing(rig);
    std::vector<int> moved; // ticks with the hand somewhere else
    for (int i = 0; i < 150; ++i) {
        still.update(rig, {});
        // Over the network, the first that is seen may be a few ticks into the wait.
        pushing.update(rig, {.push_wait = i < 10 ? 0 : std::max(0, 53 - i)});
        if (glm::distance(place_of(still, "hand_r"), place_of(pushing, "hand_r")) > 0.05f) {
            moved.push_back(i);
        }
    }
    REQUIRE(!moved.empty());
    CHECK(moved.front() >= 10);
    CHECK(moved.front() < 16);
    CHECK(moved.back() < 60);
}

TEST_CASE("player animation: the feet stay on the ground, and hold it while the body passes") {
    const game::Rig& rig = player_rig();
    for (const float speed : {4.f, 7.f}) {
        CAPTURE(speed);
        game::Animator animator(rig);
        const Situation walking{.velocity = {0.f, speed}};
        for (int i = 0; i < 60; ++i) {
            animator.update(rig, walking);
        }
        float lowest = 1.f;
        float slip = 0.f;
        int held = 0;
        for (int i = 0; i < 120; ++i) {
            const std::array before{place_of(animator, "foot_l"), place_of(animator, "foot_r")};
            animator.update(rig, walking);
            const std::array after{place_of(animator, "foot_l"), place_of(animator, "foot_r")};
            for (size_t foot = 0; foot < 2; ++foot) {
                lowest = std::min(lowest, after[foot].y);
                // On the ground, under the body, and not on the way to the front.
                if (after[foot].y < kAnkle + 0.04f && std::abs(after[foot].z) < 0.2f &&
                    after[foot].z > before[foot].z) {
                    slip += (after[foot].z - before[foot].z) * static_cast<float>(kTickRate) - speed;
                    ++held;
                }
            }
        }
        CHECK(lowest > kAnkle - 0.03f);
        CHECK(lowest < kAnkle + 0.03f);
        REQUIRE(held > 10);
        CHECK(std::abs(slip / static_cast<float>(held)) < speed * 0.2f);
    }
}

TEST_CASE("player animation: the legs go where the body goes, and the chest looks ahead") {
    const game::Rig& rig = player_rig();
    const auto after = [&](Vec2 velocity) {
        game::Animator animator(rig);
        for (int i = 0; i < 60; ++i) {
            animator.update(rig, {.velocity = velocity});
        }
        const std::vector<Mat4> places = places_of(animator);
        const Vec3 hips = -Vec3(places[rig.hips][2]);
        const Vec3 chest = -Vec3(places[rig.skeleton.find("chest")][2]);
        CHECK(chest.z < -0.9f);
        return glm::normalize(Vec3(hips.x, 0.f, hips.z));
    };
    CHECK(after({0.f, 4.f}).z < -0.95f);
    CHECK(after({4.f, 0.f}).x > 0.95f);
    CHECK(after({-4.f, 0.f}).x < -0.95f);
    CHECK(after({0.f, -4.f}).z < -0.95f); // backwards, still facing ahead
}

TEST_CASE("player animation: bodies never jump from one pose to another") {
    Stage stage([] {
        static const std::string arena =
            must(read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/scenes/arena.json"));
        return std::string_view(arena);
    }());
    const game::Rig& rig = player_rig();
    std::array<std::optional<game::Animator>, 2> bodies;
    float furthest = 0.f;
    std::array<bool, 4> seen{};
    game::Bots bots;
    for (int i = 0; i < 2400; ++i) {
        for (SlotCommand& command : stage.commands) {
            command.command = bots.command(stage.world, command.slot, command.slot == 0);
        }
        game::tick(stage.world, stage.commands);
        for (uint8_t slot = 0; slot < 2; ++slot) {
            const Entity player = stage.world.find(slot == 0 ? "player_0" : "player_1");
            if (player == kNoEntity) {
                continue;
            }
            const Situation now = game::situation_of(stage.world, player);
            std::optional<game::Animator>& body = bodies[slot];
            const bool first = !body;
            if (first) {
                body.emplace(rig);
            }
            const std::vector<Mat4> before = places_of(*body);
            body->update(rig, now);
            seen[static_cast<size_t>(body->motion())] = true;
            const std::vector<Mat4> after = places_of(*body);
            for (size_t joint = 0; joint < after.size() && !first && !now.placed; ++joint) {
                furthest = std::max(furthest, glm::distance(Vec3(before[joint][3]), Vec3(after[joint][3])));
            }
        }
    }
    CHECK(seen[static_cast<size_t>(Motion::Ground)]);
    CHECK(seen[static_cast<size_t>(Motion::Fall)]);
    CAPTURE(furthest);
    // Meters in a tick. The fastest are the hands, which come down from over the head in 0.12 s when a fall
    // ends; without that time, they would move more than one meter.
    CHECK(furthest < 0.5f);
}

TEST_CASE("player animation: the game is the same with and without it") {
    const std::string arena =
        must(read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/scenes/arena.json"));
    std::array<uint64_t, 2> hashes{};
    for (const bool watched : {true, false}) {
        Stage stage(arena);
        stage.watched = watched;
        render::Frame frame;
        game::Bots bots;
        for (int i = 0; i < 900; ++i) {
            for (SlotCommand& command : stage.commands) {
                command.command = bots.command(stage.world, command.slot, command.slot == 0);
            }
            game::tick(stage.world, stage.commands);
            stage.capture();
            if (watched) {
                stage.extractor.extract(0.5f, frame);
            }
        }
        CHECK(frame.joints.size() == (watched ? 2 * player_rig().skeleton.joints.size() : 0));
        Snapshot snapshot;
        stage.world.save(snapshot);
        hashes[watched ? 0 : 1] = hash_snapshot(snapshot);
    }
    CHECK(hashes[0] == hashes[1]);
}

TEST_CASE("player animation: the model changes with the game open, and the body goes on") {
    Stage stage(kSmall);
    stage.run(5);
    render::Frame frame;
    stage.extractor.extract(1.f, frame);
    const size_t joints = frame.joints.size();
    REQUIRE(joints == 2 * player_rig().skeleton.joints.size());
    CHECK(must(stage.extractor.reload("models/player.glb")));
    stage.extractor.extract(1.f, frame);
    CHECK(frame.joints.empty()); // until the next tick
    stage.run(1);
    stage.extractor.extract(1.f, frame);
    CHECK(frame.joints.size() == joints);
}

TEST_CASE("player animation: a model without a clip or a joint says what it lacks") {
    assets::Model model = must(assets::load_model(cooked_assets(), "models/player.glb"));
    std::vector<assets::Clip> clips = model.clips;
    std::erase_if(clips, [](const assets::Clip& clip) { return clip.name == "run"; });
    const Result<game::Rig> no_run = game::make_rig(model.skeleton, clips);
    REQUIRE_FALSE(no_run);
    CHECK(no_run.error().message.contains("needs the animation 'run'; it has: "));
    CHECK(no_run.error().message.contains("idle"));
    model.skeleton.joints[model.skeleton.find("spine")].name = "back";
    const Result<game::Rig> no_spine = game::make_rig(model.skeleton, model.clips);
    REQUIRE_FALSE(no_spine);
    CHECK(no_spine.error().message.contains("'spine'"));
}

TEST_CASE("image: the players in every motion, each with its color") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const assets::Model model = must(assets::load_model(cooked_assets(), "models/player.glb"));
    const std::vector<render::Part> parts = must(renderer->add_model("player", model));
    const render::MeshId floor =
        must(renderer->add_mesh("floor", assets::pack(assets::make_box({12.f, 0.1f, 6.f}))));
    const game::Rig& rig = player_rig();

    struct Shown {
        Situation first; // for one tick
        Situation then;
        int ticks = 0;
    };

    const std::array shown{
        Shown{.first = {}, .then = {}, .ticks = 30},
        Shown{.first = {}, .then = {.velocity = {0.f, 4.f}}, .ticks = 41},
        Shown{.first = {}, .then = {.velocity = {0.f, 7.f}}, .ticks = 47},
        Shown{.first = {.on_ground = false, .jumped = true},
              .then = {.rising = 2.f, .on_ground = false},
              .ticks = 20},
        Shown{.first = {.push_wait = 45}, .then = {}, .ticks = 14},
        Shown{.first = {.on_ground = false, .was_pushed = true}, .then = {.on_ground = false}, .ticks = 20},
        Shown{.first = {.won = true}, .then = {.won = true}, .ticks = 72},
        Shown{.first = {}, .then = {.velocity = {4.f, 0.f}}, .ticks = 50},
    };
    // The colors of the start points of the arena, as linear light.
    const std::array colors{Vec4(0.073f, 0.263f, 0.787f, 1.f), Vec4(0.787f, 0.263f, 0.073f, 1.f),
                            Vec4(0.1f, 0.52f, 0.13f, 1.f), Vec4(0.69f, 0.13f, 0.448f, 1.f)};
    render::Frame frame;
    frame.instances.push_back({.transform = glm::translate(Mat4(1.f), Vec3(0.f, kFloor - 0.1f, 0.f)),
                               .tint = Vec4(0.25f, 0.25f, 0.25f, 1.f),
                               .mesh = floor});
    for (size_t i = 0; i < shown.size(); ++i) {
        game::Animator animator(rig);
        animator.update(rig, {});
        animator.update(rig, shown[i].first);
        for (int tick = 0; tick < shown[i].ticks; ++tick) {
            animator.update(rig, shown[i].then);
        }
        const std::vector<Mat4> places = places_of(animator);
        const auto first = static_cast<uint32_t>(frame.joints.size());
        frame.joints.resize(first + places.size());
        assets::to_skin(rig.skeleton, places, std::span(frame.joints).subspan(first));
        const Mat4 at = glm::translate(Mat4(1.f), Vec3(1.45f * (static_cast<float>(i) - 3.5f), 0.f, 0.f)) *
                        glm::mat4_cast(quat_from_axis_angle(kUp, deg_to_rad(215.f)));
        for (const render::Part& part : parts) {
            frame.instances.push_back({.transform = at,
                                       .tint = colors[i % colors.size()],
                                       .mesh = part.mesh,
                                       .material = part.material,
                                       .first_joint = first,
                                       .joint_count = static_cast<uint32_t>(places.size())});
        }
    }
    render::Camera camera = render::look_from({0.f, 1.2f, 9.5f}, {0.f, 0.1f, 0.f});
    camera.fov_y = deg_to_rad(28.f);
    frame.views = {{.camera = camera}};
    const assets::Picture picture = must(renderer->capture(frame, {.width = 960, .height = 360}));
    check_reference("player_motions", picture, renderer->gpu());
}
