#pragma once

// Joints that move the vertices of a model, and clips that move the joints. Plain data and pure functions:
// who draws decides the time, and nothing here depends on another clip having played before.

#include "core/math.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nr::assets {

inline constexpr uint32_t kNoJoint = UINT32_MAX;
// Of a model. The kitchen refuses more.
inline constexpr uint32_t kMaxJoints = 128;

// Where a joint is inside the one above it.
struct JointPose {
    Vec3 translation{0.f};
    Quat rotation = quat_from_xyzw(0.f, 0.f, 0.f, 1.f);
    Vec3 scale{1.f};
};

struct Joint {
    std::string name;
    uint32_t parent = kNoJoint; // before this one in the list
    JointPose rest;
    // From the model, as its vertices are, to the joint.
    Mat4 inverse_bind{1.f};
};

struct Skeleton {
    std::vector<Joint> joints;

    // kNoJoint when there is none.
    uint32_t find(std::string_view name) const;
};

// Up to four joints move a vertex. The weights add up to 255.
struct VertexSkin {
    std::array<uint8_t, 4> joints{};
    std::array<uint8_t, 4> weights{};

    bool operator==(const VertexSkin&) const = default;
};

// The values of one thing in time. Between two of them it goes from one to the other, or waits for the next
// when it steps. Empty: it stays as in Joint::rest.
template <class T>
struct Track {
    std::vector<float> times; // seconds, growing
    std::vector<T> values;    // one for each time
    bool steps = false;
};

struct JointTracks {
    Track<Vec3> translation;
    Track<Quat> rotation;
    Track<Vec3> scale;
};

struct Clip {
    std::string name;
    float seconds = 0.f;
    std::vector<JointTracks> joints; // one for each of the skeleton's
};

// The pose at a time of the clip. Before the start and after the end it is that of the start and of the end;
// a clip that repeats is given the remainder of its length. `out` has one for each joint.
void sample(const Skeleton& skeleton, const Clip& clip, float seconds, std::span<JointPose> out);

// Moves `pose` toward `other`: 0 leaves it as it is, and 1 makes it the other.
void blend(std::span<JointPose> pose, std::span<const JointPose> other, float weight);

// Where each joint is in the model.
void to_model(const Skeleton& skeleton, std::span<const JointPose> pose, std::span<Mat4> out);

// What moves the vertices of the model from where they were made to the pose.
void to_skin(const Skeleton& skeleton, std::span<const Mat4> in_model, std::span<Mat4> out);

// A vertex moved by to_skin()'s matrices, as shaders/skin.slang does.
Vec3 skinned(const Vec3& position, const VertexSkin& skin, std::span<const Mat4> matrices);

} // namespace nr::assets
