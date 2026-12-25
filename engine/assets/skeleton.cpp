#include "assets/skeleton.h"

#include "core/assert.h"

#include <algorithm>

namespace nr::assets {

namespace {

Vec3 between(const Vec3& a, const Vec3& b, float t) {
    return glm::mix(a, b, t);
}

Quat between(const Quat& a, const Quat& b, float t) {
    return glm::normalize(glm::slerp(a, b, t)); // the short way around
}

template <class T>
void sample(const Track<T>& track, float seconds, T& out) {
    if (track.times.empty()) {
        return;
    }
    const auto next = std::ranges::upper_bound(track.times, seconds);
    const auto index = static_cast<size_t>(next - track.times.begin());
    if (index == 0 || index == track.times.size()) {
        out = track.values[index == 0 ? 0 : index - 1];
        return;
    }
    const T& before = track.values[index - 1];
    if (track.steps) {
        out = before;
        return;
    }
    const float start = track.times[index - 1];
    out = between(before, track.values[index], (seconds - start) / (track.times[index] - start));
}

Mat4 matrix_of(const JointPose& pose) {
    const Mat3 turned = glm::mat3_cast(pose.rotation);
    return {Vec4(turned[0] * pose.scale.x, 0.f), Vec4(turned[1] * pose.scale.y, 0.f),
            Vec4(turned[2] * pose.scale.z, 0.f), Vec4(pose.translation, 1.f)};
}

} // namespace

uint32_t Skeleton::find(std::string_view name) const {
    const auto found = std::ranges::find(joints, name, &Joint::name);
    return found != joints.end() ? static_cast<uint32_t>(found - joints.begin()) : kNoJoint;
}

void sample(const Skeleton& skeleton, const Clip& clip, float seconds, std::span<JointPose> out) {
    NR_ASSERT(out.size() == skeleton.joints.size() && clip.joints.size() == out.size(),
              "clip '{}' moves {} joints, the skeleton has {} and the pose {}", clip.name, clip.joints.size(),
              skeleton.joints.size(), out.size());
    for (size_t i = 0; i < out.size(); ++i) {
        const JointTracks& tracks = clip.joints[i];
        out[i] = skeleton.joints[i].rest;
        sample(tracks.translation, seconds, out[i].translation);
        sample(tracks.rotation, seconds, out[i].rotation);
        sample(tracks.scale, seconds, out[i].scale);
    }
}

void blend(std::span<JointPose> pose, std::span<const JointPose> other, float weight) {
    NR_ASSERT(pose.size() == other.size(), "poses of {} and {} joints", pose.size(), other.size());
    for (size_t i = 0; i < pose.size(); ++i) {
        pose[i].translation = between(pose[i].translation, other[i].translation, weight);
        pose[i].rotation = between(pose[i].rotation, other[i].rotation, weight);
        pose[i].scale = between(pose[i].scale, other[i].scale, weight);
    }
}

void to_model(const Skeleton& skeleton, std::span<const JointPose> pose, std::span<Mat4> out) {
    NR_ASSERT(pose.size() == skeleton.joints.size() && out.size() == pose.size(),
              "a pose of {} joints and {} matrices for a skeleton of {}", pose.size(), out.size(),
              skeleton.joints.size());
    for (size_t i = 0; i < pose.size(); ++i) {
        const uint32_t parent = skeleton.joints[i].parent;
        const Mat4 inside = matrix_of(pose[i]);
        out[i] = parent == kNoJoint ? inside : out[parent] * inside;
    }
}

void to_skin(const Skeleton& skeleton, std::span<const Mat4> in_model, std::span<Mat4> out) {
    NR_ASSERT(in_model.size() == skeleton.joints.size() && out.size() == in_model.size(),
              "{} places and {} matrices for a skeleton of {}", in_model.size(), out.size(),
              skeleton.joints.size());
    for (size_t i = 0; i < in_model.size(); ++i) {
        out[i] = in_model[i] * skeleton.joints[i].inverse_bind;
    }
}

Vec3 skinned(const Vec3& position, const VertexSkin& skin, std::span<const Mat4> matrices) {
    Vec3 moved(0.f);
    for (size_t i = 0; i < 4; ++i) {
        if (skin.weights[i] != 0) {
            moved += Vec3(matrices[skin.joints[i]] * Vec4(position, 1.f)) *
                     (static_cast<float>(skin.weights[i]) / 255.f);
        }
    }
    return moved;
}

} // namespace nr::assets
