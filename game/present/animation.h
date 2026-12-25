#pragma once

// How a player's body moves, decided from the World after each tick and never written to it. Only numbers:
// the poses go to the renderer in Extractor::extract().
//
// A model that follows a player has the clips named in Moves and the joints "hips" and "spine", such as
// models/player.glb (assets/_source/make_character.py).

#include "assets/skeleton.h"
#include "core/error.h"
#include "core/math.h"
#include "sim/fsm.h"
#include "sim/world.h"

#include <cstdint>
#include <span>
#include <vector>

namespace game {

// What the whole body does. Walking and running are the same state: the speed mixes their clips. Pushing goes
// over any of them, only from the waist up.
enum class Motion : uint8_t { Ground, Jump, Fall, Win };
enum class MotionTrigger : uint8_t { Jumped, Fell, Landed, Won, Restarted };

inline constexpr nr::Transition<Motion, MotionTrigger> kMotionTable[] = {
    {Motion::Ground, MotionTrigger::Jumped, Motion::Jump},
    {Motion::Ground, MotionTrigger::Fell, Motion::Fall},
    {Motion::Ground, MotionTrigger::Won, Motion::Win},
    {Motion::Jump, MotionTrigger::Fell, Motion::Fall},
    {Motion::Jump, MotionTrigger::Landed, Motion::Ground},
    {Motion::Fall, MotionTrigger::Landed, Motion::Ground},
    {Motion::Jump, MotionTrigger::Restarted, Motion::Ground},
    {Motion::Fall, MotionTrigger::Restarted, Motion::Ground},
    {Motion::Win, MotionTrigger::Restarted, Motion::Ground},
};
static_assert(nr::valid_table(kMotionTable));

// Clips by their place in the model.
struct Moves {
    uint32_t idle = 0;
    uint32_t walk = 0;
    uint32_t run = 0;
    uint32_t jump = 0;
    uint32_t fall = 0;
    uint32_t push = 0;
    uint32_t win = 0;
};

// The moving side of a model.
struct Rig {
    nr::assets::Skeleton skeleton;
    std::vector<nr::assets::Clip> clips;
    Moves moves;
    uint32_t hips = 0;
    uint32_t spine = 0;
    std::vector<bool> upper; // by joint: the spine and what it holds
};

// Fails when a clip or a joint is missing, listing what there is.
nr::Result<Rig> make_rig(nr::assets::Skeleton skeleton, std::vector<nr::assets::Clip> clips);

// What a tick says about a player.
struct Situation {
    nr::Vec2 velocity{0.f}; // over the ground, to the right and forward, as the body faces
    float rising = 0.f;     // meters per second
    float walk_speed = 4.f;
    float run_speed = 7.f;
    float jump_speed = 5.f;
    bool on_ground = true;
    int32_t push_wait =
        0;               // of PlayerControlled: when it goes up, there was a push, even with nobody in reach
    bool jumped = false; // in this tick, as the next two
    bool was_pushed = false;
    bool placed = false; // at a start point
    bool won = false;    // the match is over, and this is the winner
};

Situation situation_of(const nr::World& world, nr::Entity player);

class Animator {
public:
    explicit Animator(const Rig& rig);

    // Once for each tick, with the rig given at first.
    void update(const Rig& rig, const Situation& now);

    // Between the last two ticks: alpha 0 is the one before, 1 the last. `out` has one for each joint.
    void pose(float alpha, std::span<nr::assets::JointPose> out) const;

    Motion motion() const { return motion_; }

private:
    void start(Motion before);
    void compute(const Rig& rig, const Situation& now);

    Motion motion_ = Motion::Ground;
    int32_t ticks_ = 0;     // in the motion
    int32_t airborne_ = 0;  // ticks since the ground was left
    int32_t push_ = -1;     // ticks since the push, or none
    int32_t push_wait_ = 0; // the last one
    float cycle_ = 0.f;     // of the steps, 0 to 1
    float turned_ = 0.f;    // of the legs, toward where the body goes, in radians
    float idle_ = 0.f;      // seconds
    bool fresh_ = true;     // nothing was shown yet
    int32_t fading_ = 0;    // ticks left of the change from fade_from_
    std::vector<nr::assets::JointPose> fade_from_;
    std::vector<nr::assets::JointPose> before_;
    std::vector<nr::assets::JointPose> now_;
    std::vector<nr::assets::JointPose> other_; // to mix
};

} // namespace game
