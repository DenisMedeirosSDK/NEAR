#include "game/present/animation.h"

#include "core/assert.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "physics/components.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace game {

using nr::assets::Clip;
using nr::assets::JointPose;
using nr::assets::Skeleton;

namespace {

// Meters covered by one cycle of the clips: make_character.py makes the feet follow the ground at these.
constexpr float kWalkMeters = 1.95f;
constexpr float kRunMeters = 3.f;

constexpr int32_t kFadeTicks = 7;     // from one motion to another
constexpr int32_t kLedgeTicks = 8;    // off the ground, on stairs and bumps, before it is a fall
constexpr int32_t kLeaveTicks = 2;    // before a jump or a push may land
constexpr float kTurnPerTick = 0.25f; // of what is left
constexpr float kMostTurn = 0.2f;     // radians in a tick, when the way changes to the other side
constexpr float kPushFadeIn = 0.06f;  // seconds
constexpr float kPushFadeOut = 0.15f;

float seconds_of(int32_t ticks) {
    return static_cast<float>(ticks) * nr::kTickSeconds;
}

float repeated(float seconds, const Clip& clip) {
    return clip.seconds > 0.f ? std::fmod(seconds, clip.seconds) : 0.f;
}

float smooth(float t) {
    const float x = std::clamp(t, 0.f, 1.f);
    return x * x * (3.f - 2.f * x);
}

// To -pi..pi.
float wrapped(float radians) {
    return std::remainder(radians, 2.f * nr::kPi);
}

} // namespace

nr::Result<Rig> make_rig(Skeleton skeleton, std::vector<Clip> clips) {
    Rig rig{.skeleton = std::move(skeleton), .clips = std::move(clips), .moves = {}, .upper = {}};
    for (const auto& [name, place] : {std::pair<std::string_view, uint32_t*>{"idle", &rig.moves.idle},
                                      {"walk", &rig.moves.walk},
                                      {"run", &rig.moves.run},
                                      {"jump", &rig.moves.jump},
                                      {"fall", &rig.moves.fall},
                                      {"push", &rig.moves.push},
                                      {"win", &rig.moves.win}}) {
        const auto found = std::ranges::find(rig.clips, name, &Clip::name);
        if (found == rig.clips.end()) {
            std::string known;
            for (const Clip& clip : rig.clips) {
                known += (known.empty() ? "" : ", ") + clip.name;
            }
            return nr::fail("a player's model needs the animation '{}'; it has: {}", name,
                            known.empty() ? "none" : known);
        }
        *place = static_cast<uint32_t>(found - rig.clips.begin());
    }
    rig.hips = rig.skeleton.find("hips");
    rig.spine = rig.skeleton.find("spine");
    if (rig.hips == nr::assets::kNoJoint || rig.spine == nr::assets::kNoJoint) {
        return nr::fail("a player's model needs the joints 'hips' and 'spine'");
    }
    rig.upper.assign(rig.skeleton.joints.size(), false);
    for (size_t i = 0; i < rig.upper.size(); ++i) {
        const uint32_t parent = rig.skeleton.joints[i].parent;
        rig.upper[i] = i == rig.spine || (parent != nr::assets::kNoJoint && rig.upper[parent]);
    }
    return rig;
}

Situation situation_of(const nr::World& world, nr::Entity entity) {
    Situation now;
    const auto& player = world.registry.get<PlayerControlled>(entity);
    now.walk_speed = player.walk_speed;
    now.run_speed = player.run_speed;
    now.jump_speed = player.jump_speed;
    now.push_wait = player.push_wait;
    if (const auto* character = world.registry.try_get<nr::physics::Character>(entity)) {
        const nr::Vec3 local =
            glm::conjugate(world.registry.get<nr::Transform>(entity).rotation) * character->velocity;
        now.velocity = {local.x, -local.z};
        now.rising = local.y;
        // Before the first step it is not known.
        now.on_ground = character->on_ground || world.tick == 0;
    }
    for (const nr::Event<PlayerJumped>& jumped : nr::events<PlayerJumped>(world)) {
        now.jumped |= jumped.data.player == entity;
    }
    for (const nr::Event<PlayerPushed>& pushed : nr::events<PlayerPushed>(world)) {
        now.was_pushed |= pushed.data.player == entity;
    }
    for (const nr::Event<PlayerPlaced>& placed : nr::events<PlayerPlaced>(world)) {
        now.placed |= placed.data.slot == player.slot;
    }
    const Match* match = find_match(world);
    now.won = match != nullptr && match->state == MatchState::Finished && match->winner == entity;
    return now;
}

Animator::Animator(const Rig& rig)
    : fade_from_(rig.skeleton.joints.size())
    , before_(rig.skeleton.joints.size())
    , now_(rig.skeleton.joints.size())
    , other_(rig.skeleton.joints.size()) {}

void Animator::start(Motion before) {
    if (motion_ == before) {
        return;
    }
    ticks_ = 0;
    fading_ = kFadeTicks;
    fade_from_ = now_;
}

void Animator::update(const Rig& rig, const Situation& now) {
    before_ = now_;
    ++ticks_;
    airborne_ = now.on_ground ? 0 : airborne_ + 1;
    const Motion before = motion_;
    if (now.placed || (motion_ == Motion::Win && !now.won)) {
        nr::advance(kMotionTable, motion_, MotionTrigger::Restarted);
    }
    if (now.jumped) {
        nr::advance(kMotionTable, motion_, MotionTrigger::Jumped);
    }
    // Lower than where the jump began, or off an edge.
    const bool drops =
        motion_ == Motion::Jump ? now.rising < -now.jump_speed - 0.5f : airborne_ >= kLedgeTicks;
    if (now.was_pushed || drops) {
        nr::advance(kMotionTable, motion_, MotionTrigger::Fell);
    }
    if (now.on_ground && !now.was_pushed && motion_ == before && ticks_ >= kLeaveTicks) {
        nr::advance(kMotionTable, motion_, MotionTrigger::Landed);
    }
    if (now.won) {
        nr::advance(kMotionTable, motion_, MotionTrigger::Won);
    }
    start(before);

    // Over the network, a tick may show the state of the next one, or of a few later.
    if (now.push_wait > push_wait_) {
        push_ = 0;
    } else if (push_ >= 0) {
        ++push_;
        if (seconds_of(push_) >= rig.clips[rig.moves.push].seconds) {
            push_ = -1;
        }
    }
    push_wait_ = now.push_wait;
    compute(rig, now);
    if (fresh_ || now.placed) {
        // Somewhere else in an instant: nothing to go through.
        fading_ = 0;
        before_ = now_;
        fresh_ = false;
    }
}

void Animator::compute(const Rig& rig, const Situation& now) {
    const auto play = [&](uint32_t clip, float seconds, std::vector<JointPose>& out) {
        nr::assets::sample(rig.skeleton, rig.clips[clip], seconds, out);
    };
    const float speed = glm::length(now.velocity);
    const float to_walk = std::clamp(speed / now.walk_speed, 0.f, 1.f);
    const float to_run =
        std::clamp((speed - now.walk_speed) / std::max(0.01f, now.run_speed - now.walk_speed), 0.f, 1.f);

    // The legs go where the body goes and the chest looks ahead. Backwards, the steps run the other way.
    float toward = 0.f;
    float way = 1.f;
    if (motion_ == Motion::Ground && speed > 0.3f) {
        toward = std::atan2(-now.velocity.x, now.velocity.y);
        if (std::abs(toward) > nr::deg_to_rad(100.f)) {
            toward = wrapped(toward + nr::kPi);
            way = -1.f;
        }
    }
    turned_ += std::clamp((toward - turned_) * kTurnPerTick, -kMostTurn, kMostTurn);
    idle_ += nr::kTickSeconds;
    cycle_ += way * speed * nr::kTickSeconds / std::lerp(kWalkMeters, kRunMeters, to_run);
    cycle_ -= std::floor(cycle_);

    const Moves& moves = rig.moves;
    switch (motion_) {
    case Motion::Ground: {
        const auto step = [&](uint32_t clip) { return cycle_ * rig.clips[clip].seconds; };
        play(moves.idle, repeated(idle_, rig.clips[moves.idle]), now_);
        play(moves.walk, step(moves.walk), other_);
        nr::assets::blend(now_, other_, smooth(to_walk));
        if (to_run > 0.f) {
            play(moves.run, step(moves.run), other_);
            nr::assets::blend(now_, other_, to_run);
        }
        break;
    }
    case Motion::Jump:
        play(moves.jump, seconds_of(ticks_), now_);
        break;
    case Motion::Fall:
        play(moves.fall, repeated(seconds_of(ticks_), rig.clips[moves.fall]), now_);
        break;
    case Motion::Win:
        play(moves.win, repeated(seconds_of(ticks_), rig.clips[moves.win]), now_);
        break;
    }
    now_[rig.hips].rotation = nr::quat_from_axis_angle(nr::kUp, turned_) * now_[rig.hips].rotation;
    now_[rig.spine].rotation = nr::quat_from_axis_angle(nr::kUp, -turned_) * now_[rig.spine].rotation;

    if (push_ >= 0) {
        const float at = seconds_of(push_);
        const float left = rig.clips[moves.push].seconds - at;
        const float weight = smooth(at / kPushFadeIn) * smooth(left / kPushFadeOut);
        play(moves.push, at, other_);
        for (size_t i = 0; i < now_.size(); ++i) {
            if (rig.upper[i]) {
                nr::assets::blend({&now_[i], 1}, {&other_[i], 1}, weight);
            }
        }
    }
    if (fading_ > 0) {
        --fading_;
        nr::assets::blend(now_, fade_from_, smooth(static_cast<float>(fading_) / kFadeTicks));
    }
}

void Animator::pose(float alpha, std::span<JointPose> out) const {
    NR_ASSERT(out.size() == now_.size(), "a pose of {} joints for a body of {}", out.size(), now_.size());
    std::ranges::copy(before_, out.begin());
    nr::assets::blend(out, now_, alpha);
}

} // namespace game
