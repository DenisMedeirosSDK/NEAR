#pragma once

// Components every game has. Game components live in game/sim; all of them are listed in the component table
// the game builds (game/sim/components.cpp).

#include "core/error.h"
#include "core/math.h"
#include "data/binary.h"
#include "data/describe.h"
#include "data/reflect.h"
#include "data/serialize.h"

#include <entt/entity/entity.hpp>

#include <cstdint>
#include <string>

namespace nr {

using Entity = entt::entity;
inline constexpr Entity kNoEntity = entt::null;

struct Transform {
    Vec3 position{0.f};
    Quat rotation = quat_from_xyzw(0.f, 0.f, 0.f, 1.f);
    Vec3 scale{1.f};
};
NR_REFLECT(Transform, position, rotation, scale)

// Position and scale move in a straight line, and the rotation takes the short way.
Transform interpolate(const Transform& from, const Transform& to, float alpha);

// The entity's id in files, dumps and logs: unique in the World. Not in the component table because files
// write it as the entity's key, not as a component.
struct Name {
    std::string value;
};
NR_REFLECT(Name, value)

// The prefab the entity was made from, so saving writes only what differs from it. Like Name, written as a
// key of the entity ("prefab": "prefabs/crate.json"), not as a component.
struct PrefabRef {
    std::string path;
};
NR_REFLECT(PrefabRef, path)

// A file in assets/ by its logical path ("models/crate.glb"), or empty. Loading a scene fails when the file
// does not exist.
struct AssetRef {
    std::string path;

    bool operator==(const AssetRef&) const = default;
};

// How an entity looks. The simulation only carries it: game/present reads it to draw, and nothing here
// depends on the renderer.
enum class VisualShape : uint8_t { Collider, Box, Sphere, Capsule };
NR_ENUM(VisualShape, Collider, Box, Sphere, Capsule)

struct Visual {
    // Collider follows the entity's collider, and is a box of `size` when it has none.
    VisualShape shape = VisualShape::Collider;
    Vec3 size{1.f};  // meters, before the Transform's scale; round shapes use x as diameter and y as height
    Vec3 color{1.f}; // sRGB, 0..1; multiplies the color of the material
    // Drawn instead of a shape. It has its own size; the Transform's scale changes it.
    AssetRef model;
    // "materials/gold.json": what the surface is made of, instead of a plain one or of the model's own.
    AssetRef material;
};
NR_REFLECT(Visual, shape, size, color, model, material)
Result<void> nr_validate(const Visual& visual);

// Light from the entity's position. Like Visual, only carried by the simulation.
enum class LightShape : uint8_t { Point, Spot };
NR_ENUM(LightShape, Point, Spot)

struct Light {
    LightShape shape = LightShape::Point;
    Vec3 color{1.f};        // sRGB, 0..1
    float intensity = 10.f; // at one meter, where the sun is around 2.5 everywhere
    // Meters. Has no default: nothing beyond it is lit, and the cost of the light grows with it.
    float range = 0.f;
    // Of a spot: where it points, turned by the Transform's rotation, and the whole width of the cone. The
    // light starts to fade at `inner_angle_deg`.
    Vec3 direction{0.f, -1.f, 0.f};
    float angle_deg = 60.f;
    float inner_angle_deg = 40.f;
    // What is in the way of the light stops it. Costs more, and few lights may have it (render/shadows.h).
    // The entity's own visual never does, so a lamp does not hide its light.
    bool shadow = false;
};
NR_REFLECT(Light, shape, color, intensity, range, direction, angle_deg, inner_angle_deg, shadow)
Result<void> nr_validate(const Light& light);

// A new one: the default reaches nowhere, which is not accepted.
inline void nr_start(Light& light) {
    light.range = 8.f;
}

// Particles that come out of the entity all the time. Like Visual, only carried by the simulation: what they
// do is in the file (engine/assets/effect.h), and they are drawn by game/present/effects.h.
struct Emitter {
    AssetRef effect; // "effects/fire.json"
};
NR_REFLECT(Emitter, effect)
Result<void> nr_validate(const Emitter& emitter);

// The light that is everywhere. One per scene; without it, a plain day.
struct Environment {
    Vec3 sun_direction{-0.4f, -1.f, -0.6f}; // of the light, from the sun
    Vec3 sun_color{1.f, 0.98f, 0.95f};      // sRGB, 0..1, like the other colors
    float sun_strength = 2.6f;              // 0 for no sun
    Vec3 ambient_color{0.88f, 0.93f, 1.f};  // comes from the whole sky, more from above
    float ambient_strength = 0.33f;
    Vec3 sky_color{0.26f, 0.29f, 0.33f}; // behind everything
    float exposure = 1.f;                // multiplies all the light, like the exposure of a photograph
};
NR_REFLECT(Environment, sun_direction, sun_color, sun_strength, ambient_color, ambient_strength, sky_color,
           exposure)
Result<void> nr_validate(const Environment& environment);

// A camera of the scene: at the entity's position, looking at `target`. `near shot --camera <entity>` uses
// one by name, and the first one by name is the scene's default.
struct Viewpoint {
    Vec3 target{0.f};
    float fov_y_deg = 60.f;
};
NR_REFLECT(Viewpoint, target, fov_y_deg)
Result<void> nr_validate(const Viewpoint& viewpoint);

} // namespace nr

template <>
struct nr::data::Codec<nr::AssetRef> {
    static constexpr Kind kKind = Kind::Asset;

    static json::Value write(const nr::AssetRef& asset, const WriteContext& context);
    static Result<void> read(const json::Value& json, nr::AssetRef& out, const ReadContext& context);

    static bool equal(const nr::AssetRef& a, const nr::AssetRef& b) { return a == b; }

    static void save(BinaryWriter& out, const nr::AssetRef& asset) { out.string(asset.path); }

    static void load(BinaryReader& in, nr::AssetRef& asset) { asset.path = in.string(); }

    static std::string layout() { return "asset"; }
};

// Entity references in files and dumps are names ("door_01"), and null when empty.
template <>
struct nr::data::Codec<nr::Entity> {
    static constexpr Kind kKind = Kind::Entity;

    static json::Value write(nr::Entity entity, const WriteContext& context);
    static Result<void> read(const json::Value& json, nr::Entity& out, const ReadContext& context);

    static bool equal(nr::Entity a, nr::Entity b) { return a == b; }
};
