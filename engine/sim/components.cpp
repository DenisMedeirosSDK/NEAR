#include "sim/components.h"

#include <format>

namespace nr {

Transform interpolate(const Transform& from, const Transform& to, float alpha) {
    // The rounding of the mix would move what is still a little each time, and shadows are redrawn for it.
    if (from.position == to.position && from.rotation == to.rotation && from.scale == to.scale) {
        return to;
    }
    return {.position = glm::mix(from.position, to.position, alpha),
            .rotation = glm::slerp(from.rotation, to.rotation, alpha),
            .scale = glm::mix(from.scale, to.scale, alpha)};
}

Result<void> nr_validate(const Visual& visual) {
    if (!visual.material.path.empty() && !visual.material.path.starts_with("materials/")) {
        return fail("material is '{}'; materials are the files in assets/materials/, as in "
                    "\"materials/gold.json\"",
                    visual.material.path);
    }
    if (!visual.model.path.empty() && (visual.shape != VisualShape::Collider || visual.size != Vec3(1.f))) {
        return fail("a model has its own shape and size: remove \"shape\" and \"size\", or \"model\"");
    }
    if (!(visual.size.x > 0.f && visual.size.y > 0.f && visual.size.z > 0.f)) {
        return fail("size must be above 0 in every axis, got [{}, {}, {}]", visual.size.x, visual.size.y,
                    visual.size.z);
    }
    if (visual.shape == VisualShape::Capsule && visual.size.y < visual.size.x) {
        return fail("a capsule's height (size y, {}) cannot be less than its diameter (size x, {})",
                    visual.size.y, visual.size.x);
    }
    for (int i = 0; i < 3; ++i) {
        if (!(visual.color[i] >= 0.f && visual.color[i] <= 1.f)) {
            return fail("color goes from 0 to 1, got [{}, {}, {}]", visual.color.x, visual.color.y,
                        visual.color.z);
        }
    }
    return {};
}

Result<void> nr_validate(const Light& light) {
    if (!(light.range > 0.f && light.range <= 1000.f)) {
        return fail("a light needs range, how many meters it reaches: more than 0 and up to 1000, got {}",
                    light.range);
    }
    if (!(light.intensity >= 0.f && light.intensity <= 1e6f)) {
        return fail("intensity goes from 0 to 1000000, got {}", light.intensity);
    }
    for (int i = 0; i < 3; ++i) {
        if (!(light.color[i] >= 0.f && light.color[i] <= 1.f)) {
            return fail("color goes from 0 to 1 in each channel; use intensity for more");
        }
    }
    if (!(light.angle_deg > 0.f && light.angle_deg <= 170.f) ||
        !(light.inner_angle_deg >= 0.f && light.inner_angle_deg <= light.angle_deg)) {
        return fail("angle_deg goes up to 170, and inner_angle_deg up to angle_deg; got {} and {}",
                    light.angle_deg, light.inner_angle_deg);
    }
    if (!(glm::length(light.direction) > 1e-3f)) {
        return fail("direction has no length");
    }
    return {};
}

Result<void> nr_validate(const Emitter& emitter) {
    if (!emitter.effect.path.starts_with("effects/") || !emitter.effect.path.ends_with(".json")) {
        return fail("an emitter needs an effect, a .json in effects/ as in \"effects/fire.json\"; got '{}'",
                    emitter.effect.path);
    }
    return {};
}

Result<void> nr_validate(const Environment& environment) {
    for (const Vec3& color : {environment.sun_color, environment.ambient_color, environment.sky_color}) {
        for (int i = 0; i < 3; ++i) {
            if (!(color[i] >= 0.f && color[i] <= 1.f)) {
                return fail("colors go from 0 to 1 in each channel; use the strengths for more");
            }
        }
    }
    if (!(glm::length(environment.sun_direction) > 1e-3f)) {
        return fail("sun_direction has no length");
    }
    if (!(environment.sun_strength >= 0.f && environment.sun_strength <= 100.f) ||
        !(environment.ambient_strength >= 0.f && environment.ambient_strength <= 100.f)) {
        return fail("sun_strength and ambient_strength go from 0 to 100, got {} and {}",
                    environment.sun_strength, environment.ambient_strength);
    }
    if (!(environment.exposure > 0.f && environment.exposure <= 100.f)) {
        return fail("exposure is above 0 and up to 100, got {}", environment.exposure);
    }
    return {};
}

Result<void> nr_validate(const Viewpoint& viewpoint) {
    if (!(viewpoint.fov_y_deg >= 1.f && viewpoint.fov_y_deg <= 170.f)) {
        return fail("fov_y_deg must be between 1 and 170, got {}", viewpoint.fov_y_deg);
    }
    return {};
}

} // namespace nr

namespace nr::data {

json::Value Codec<AssetRef>::write(const AssetRef& asset, const WriteContext& /*context*/) {
    return json::Value::from_string(asset.path);
}

Result<void> Codec<AssetRef>::read(const json::Value& json, AssetRef& out, const ReadContext& context) {
    if (!json.is(json::Type::String)) {
        return expected(context, json, "an asset path such as \"models/crate.glb\", or \"\" for none");
    }
    if (!json.text.empty() && context.references != nullptr) {
        if (const Result<void> found = context.references->check_asset(json.text); !found) {
            return error_at(context, json.at, found.error().message);
        }
    }
    out.path = json.text;
    return {};
}

json::Value Codec<Entity>::write(Entity entity, const WriteContext& context) {
    if (entity == kNoEntity) {
        return json::Value::null();
    }
    const auto handle = entt::to_integral(entity);
    if (context.references != nullptr) {
        if (const std::string_view name = context.references->name_of_handle(handle); !name.empty()) {
            return json::Value::from_string(std::string(name));
        }
    }
    // A handle without a name: only from code that writes without a World. Readable, and refused on load.
    return json::Value::from_string(std::format("#{}", handle));
}

Result<void> Codec<Entity>::read(const json::Value& json, Entity& out, const ReadContext& context) {
    if (json.is(json::Type::Null)) {
        out = kNoEntity;
        return {};
    }
    if (!json.is(json::Type::String)) {
        return expected(context, json, "an entity name or null");
    }
    if (context.references == nullptr) {
        return error_at(context, json.at,
                        std::format("entity reference '{}' needs a World to resolve", json.text));
    }
    const std::optional<uint32_t> handle = context.references->find_handle(json.text);
    if (!handle) {
        return error_at(context, json.at, std::format("no entity named '{}'", json.text));
    }
    out = Entity{*handle};
    return {};
}

} // namespace nr::data
