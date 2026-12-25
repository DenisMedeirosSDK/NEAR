#include "render/shadows.h"

#include "core/hash.h"
#include "render/clusters.h"

#include <algorithm>
#include <cmath>

namespace nr::render {

namespace {

constexpr float kNear = 0.05f; // meters

// Wider cones lose too much detail in one tile.
constexpr float kNarrowest = 0.5f; // the cosine of half of 120 degrees

uint32_t tiles_of(const Light& light) {
    return light.cos_outer >= kNarrowest ? 1 : 6;
}

template <class T>
uint64_t mixed(const T& value, uint64_t seed) {
    return hash_bytes(std::as_bytes(std::span(&value, 1)), seed);
}

// Room for the border around what the tile is for.
float widened(float tangent) {
    constexpr float kInside = 1.f - 2.f * kShadowBorder / static_cast<float>(kShadowTileSize);
    return 2.f * std::atan(tangent / kInside);
}

Camera camera_of(const Light& light, uint32_t count, uint32_t tile) {
    // In the order that the shader counts them.
    constexpr std::array kFaces{Vec3(1.f, 0.f, 0.f),  Vec3(-1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f),
                                Vec3(0.f, -1.f, 0.f), Vec3(0.f, 0.f, 1.f),  Vec3(0.f, 0.f, -1.f)};
    Camera camera = look_from(light.position, light.position + (count == 1 ? light.direction : kFaces[tile]));
    const float cosine = light.cos_outer;
    camera.fov_y = widened(count == 1 ? std::sqrt(1.f - cosine * cosine) / cosine : 1.f);
    camera.z_near = kNear;
    return camera;
}

} // namespace

Result<void> ShadowCache::plan(const Frame& frame, std::span<const assets::Sphere> bounds,
                               uint64_t geometry) {
    tiles_.clear();
    of_lights_.assign(frame.lights.size(), {});
    hashes_.assign(frame.lights.size(), 0);
    for (Drawn& drawn : drawn_) {
        drawn.used = false;
    }
    uint32_t wanted = 0;
    // First every light that keeps its tiles, and then the others take what is left.
    for (size_t i = 0; i < frame.lights.size(); ++i) {
        const Light& light = frame.lights[i];
        if (!light.shadow) {
            continue;
        }
        wanted += tiles_of(light);
        uint64_t hash = mixed(light.position, geometry);
        hash = mixed(light.direction, hash);
        hash = mixed(Vec2(light.range, light.cos_outer), hash);
        const assets::Sphere reach = bounds_of(light);
        for (size_t j = 0; j < frame.instances.size(); ++j) {
            const Instance& instance = frame.instances[j];
            const Vec3 apart = bounds[j].center - reach.center;
            const float touching = bounds[j].radius + reach.radius;
            if (instance.shadow && glm::dot(apart, apart) < touching * touching) {
                hash = mixed(instance.mesh.index, mixed(instance.transform, hash));
                hash = hash_bytes(
                    std::as_bytes(
                        std::span(frame.joints).subspan(instance.first_joint, instance.joint_count)),
                    hash);
            }
        }
        hashes_[i] = hash;
        const auto kept = std::ranges::find_if(
            drawn_, [&](const Drawn& drawn) { return drawn.hash == hash && drawn.count == tiles_of(light); });
        if (kept != drawn_.end()) {
            kept->used = true;
        }
    }
    if (wanted > kShadowTiles) {
        return fail(
            "the lights with shadow need {} tiles, and there are {}: a narrow spot takes 1, any other "
            "takes 6 (engine/render/shadows.h)",
            wanted, kShadowTiles);
    }
    std::erase_if(drawn_, [](const Drawn& drawn) { return !drawn.used; });
    free_.clear();
    for (uint32_t place = kShadowTiles; place-- > 0;) {
        const bool taken = std::ranges::any_of(drawn_, [&](const Drawn& drawn) {
            return std::ranges::contains(std::span(drawn.places).first(drawn.count), place);
        });
        if (!taken) {
            free_.push_back(place);
        }
    }
    for (size_t i = 0; i < frame.lights.size(); ++i) {
        const Light& light = frame.lights[i];
        if (!light.shadow) {
            continue;
        }
        const uint32_t count = tiles_of(light);
        auto drawn = std::ranges::find_if(
            drawn_, [&](const Drawn& other) { return other.hash == hashes_[i] && other.count == count; });
        const bool redraw = drawn == drawn_.end();
        if (redraw) {
            Drawn added{.hash = hashes_[i], .count = count};
            for (uint32_t tile = 0; tile < count; ++tile) {
                added.places[tile] = free_.back();
                free_.pop_back();
            }
            drawn = drawn_.insert(drawn_.end(), added);
        }
        of_lights_[i] = {.first = static_cast<uint32_t>(tiles_.size()), .count = count};
        for (uint32_t tile = 0; tile < count; ++tile) {
            tiles_.push_back({.camera = camera_of(light, count, tile),
                              .reach = bounds_of(light),
                              .place = drawn->places[tile],
                              .redraw = redraw});
        }
    }
    return {};
}

} // namespace nr::render
