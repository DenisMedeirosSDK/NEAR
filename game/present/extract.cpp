#include "game/present/extract.h"

#include "assets/cooked.h"
#include "assets/material.h"
#include "core/file.h"
#include "core/hash.h"
#include "game/present/color.h"
#include "game/sim/components.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>

namespace game {

namespace {

constexpr uint32_t kNowhere = UINT32_MAX;

nr::Vec4 linear(const nr::Vec3& srgb) {
    return {to_linear(srgb), 1.f};
}

nr::Mat4 matrix(const nr::Transform& transform, const nr::Vec3& size) {
    nr::Mat4 m = glm::mat4_cast(transform.rotation);
    m[0] *= transform.scale.x * size.x;
    m[1] *= transform.scale.y * size.y;
    m[2] *= transform.scale.z * size.z;
    m[3] = nr::Vec4(transform.position, 1.f);
    return m;
}

nr::render::Light lamp(const nr::Light& light, const nr::Transform& transform) {
    nr::render::Light lamp{.position = transform.position,
                           .range = light.range,
                           .color = nr::Vec3(linear(light.color)) * light.intensity,
                           .shadow = light.shadow};
    if (light.shape == nr::LightShape::Spot) {
        lamp.direction = glm::normalize(transform.rotation * light.direction);
        lamp.cos_inner = std::cos(nr::deg_to_rad(light.inner_angle_deg * 0.5f));
        lamp.cos_outer = std::cos(nr::deg_to_rad(light.angle_deg * 0.5f));
    }
    return lamp;
}

// The lowest and the highest of the box around every vertex.
std::pair<nr::Vec3, nr::Vec3> corners(const nr::assets::Model& model) {
    nr::Vec3 low(std::numeric_limits<float>::max());
    nr::Vec3 high(std::numeric_limits<float>::lowest());
    for (const nr::assets::ModelPart& part : model.parts) {
        for (const nr::assets::PackedVertex& vertex : part.mesh.vertices) {
            const nr::Vec3 fraction{vertex.position[0], vertex.position[1], vertex.position[2]};
            const nr::Vec3 position = part.mesh.cube.origin + fraction * (part.mesh.cube.size / 65535.f);
            low = glm::min(low, position);
            high = glm::max(high, position);
        }
    }
    return {low, high};
}

} // namespace

Loader loader_for(nr::render::Renderer& renderer) {
    return {
        .model = [&renderer](std::string_view name,
                             const nr::assets::Model& model) { return renderer.add_model(name, model); },
        .texture =
            [&renderer](std::string_view name, const nr::assets::Texture& texture) {
                return renderer.add_texture(name, texture);
            },
        .material =
            [&renderer](const nr::render::Material& material) { return renderer.add_material(material); },
        .replace_texture =
            [&renderer](nr::render::TextureId id, std::string_view name, const nr::assets::Texture& texture) {
                return renderer.replace_texture(id, name, texture);
            },
        .replace_material =
            [&renderer](nr::render::MaterialId id, const nr::render::Material& material) {
                return renderer.replace_material(id, material);
            },
        .remove_model =
            [&renderer](std::span<const nr::render::Part> parts) { renderer.remove_model(parts); }};
}

nr::Result<uint32_t> Extractor::load(std::string_view name, const nr::assets::Model& model) {
    nr::Result<std::vector<nr::render::Part>> parts = loader_.model(name, model);
    if (!parts) {
        return std::unexpected(std::move(parts).error());
    }
    const auto [low, high] = corners(model);
    models_.push_back({.parts = std::move(*parts),
                       .low = low,
                       .high = high,
                       .skeleton = model.skeleton,
                       .clips = model.clips,
                       .rig = {}});
    return static_cast<uint32_t>(models_.size() - 1);
}

nr::Result<uint32_t> Extractor::load_shape(std::string_view name, nr::assets::Mesh mesh) {
    nr::assets::Model model;
    model.parts.push_back({.mesh = std::move(mesh)});
    return load(name, model);
}

nr::Result<uint32_t> Extractor::box_shape() {
    if (box_ == kNoModel) {
        const nr::Result<uint32_t> loaded =
            load_shape("box", nr::assets::pack(nr::assets::make_box(nr::Vec3(0.5f))));
        if (!loaded) {
            return loaded;
        }
        box_ = *loaded;
    }
    return box_;
}

nr::Result<uint32_t> Extractor::sphere() {
    if (sphere_ == kNoModel) {
        const nr::Result<uint32_t> loaded = load_shape("sphere", nr::assets::make_round(0.5f, 0.f));
        if (!loaded) {
            return loaded;
        }
        sphere_ = *loaded;
    }
    return sphere_;
}

nr::Result<uint32_t> Extractor::capsule(float radius, float half_height) {
    for (const Capsule& known : capsules_) {
        if (known.radius == radius && known.half_height == half_height) {
            return known.model;
        }
    }
    const nr::Result<uint32_t> loaded = load_shape(std::format("capsule {}x{}", radius, half_height),
                                                   nr::assets::make_round(radius, half_height));
    if (loaded) {
        capsules_.push_back({.radius = radius, .half_height = half_height, .model = *loaded});
    }
    return loaded;
}

nr::Result<uint32_t> Extractor::file(const nr::AssetRef& asset) {
    const uint64_t key = nr::hash_string(asset.path);
    if (const auto known = files_.find(key); known != files_.end()) {
        return known->second;
    }
    const nr::Result<nr::assets::Model> model = nr::assets::load_model(folders_.cooked, asset.path);
    if (!model) {
        return std::unexpected(model.error());
    }
    const nr::Result<uint32_t> loaded = load(asset.path, *model);
    if (loaded) {
        files_.emplace(key, *loaded);
    }
    return loaded;
}

nr::Result<nr::render::TextureId> Extractor::texture(const std::string& path) {
    if (path.empty()) {
        return nr::render::TextureId{};
    }
    const uint64_t key = nr::hash_string(path);
    if (const auto known = textures_.find(key); known != textures_.end()) {
        return known->second;
    }
    const nr::Result<nr::assets::Texture> texture = nr::assets::load_texture(folders_.cooked, path);
    if (!texture) {
        return std::unexpected(texture.error());
    }
    const nr::Result<nr::render::TextureId> loaded = loader_.texture(path, *texture);
    if (loaded) {
        textures_.emplace(key, *loaded);
    }
    return loaded;
}

nr::Result<nr::render::Material> Extractor::read_material(const std::string& path) {
    const nr::Result<nr::assets::MaterialFile> file = nr::assets::load_material(folders_.assets, path);
    if (!file) {
        return std::unexpected(file.error());
    }
    nr::render::Material material{.base_color = linear(file->color),
                                  .emission = nr::Vec3(linear(file->emission)) * file->emission_strength,
                                  .metallic = file->metallic,
                                  .roughness = file->roughness,
                                  .tile_meters = file->tile_meters};

    struct Slot {
        const std::string& path;
        nr::render::TextureId& id;
    };

    for (const Slot& slot : {Slot{file->color_texture, material.color_texture},
                             Slot{file->surface_texture, material.surface_texture},
                             Slot{file->normal_texture, material.normal_texture},
                             Slot{file->emission_texture, material.emission_texture}}) {
        const nr::Result<nr::render::TextureId> id = texture(slot.path);
        if (!id) {
            return std::unexpected(nr::Error(id.error()).with(std::format("in material '{}'", path)));
        }
        slot.id = *id;
    }
    return material;
}

nr::Result<nr::render::MaterialId> Extractor::material(const nr::AssetRef& asset) {
    const uint64_t key = nr::hash_string(asset.path);
    if (const auto known = materials_.find(key); known != materials_.end()) {
        return known->second;
    }
    const nr::Result<nr::render::Material> material = read_material(asset.path);
    if (!material) {
        return std::unexpected(material.error());
    }
    const nr::Result<nr::render::MaterialId> loaded = loader_.material(*material);
    if (loaded) {
        materials_.emplace(key, *loaded);
    }
    return loaded;
}

nr::Result<bool> Extractor::reload(const std::string& path) {
    if (path == nr::assets::kQualityPath) {
        return load_quality().transform([] { return true; });
    }
    if (nr::Result<bool> effect = effects_.reload(path); !effect || *effect) {
        return effect;
    }
    const uint64_t key = nr::hash_string(path);
    if (const auto known = textures_.find(key); known != textures_.end()) {
        const nr::Result<nr::assets::Texture> texture = nr::assets::load_texture(folders_.cooked, path);
        if (!texture) {
            return std::unexpected(texture.error());
        }
        return loader_.replace_texture(known->second, path, *texture).transform([] { return true; });
    }
    if (const auto known = materials_.find(key); known != materials_.end()) {
        const nr::Result<nr::render::Material> material = read_material(path);
        if (!material) {
            return std::unexpected(material.error());
        }
        return loader_.replace_material(known->second, *material).transform([] { return true; });
    }
    if (const auto known = files_.find(key); known != files_.end()) {
        const nr::Result<nr::assets::Model> model = nr::assets::load_model(folders_.cooked, path);
        if (!model) {
            return std::unexpected(model.error());
        }
        std::optional<Rig> rig;
        if (models_[known->second].rig) {
            nr::Result<Rig> made = make_rig(model->skeleton, model->clips);
            if (!made) {
                return forward_error(std::move(made), "in model '{}'", path);
            }
            rig = std::move(*made);
        }
        // The new one may have other parts, so it has other ids.
        nr::Result<std::vector<nr::render::Part>> parts = loader_.model(path, *model);
        if (!parts) {
            return std::unexpected(std::move(parts).error());
        }
        Loaded& drawn = models_[known->second];
        loader_.remove_model(drawn.parts);
        const auto [low, high] = corners(*model);
        drawn = {.parts = std::move(*parts),
                 .low = low,
                 .high = high,
                 .skeleton = model->skeleton,
                 .clips = model->clips,
                 .rig = std::move(rig)};
        // They start again in the next tick; until then, the model is drawn as it was made.
        for (Drawn& other : current_.drawn) {
            if (other.model == known->second) {
                other.body = kNoBody;
            }
        }
        std::erase_if(bodies_, [&](const Body& body) { return body.model == known->second; });
        for (Drawn& other : current_.drawn) {
            const auto body = std::ranges::find(bodies_, other.entity, &Body::entity);
            other.body = body != bodies_.end() ? static_cast<uint32_t>(body - bodies_.begin()) : kNoBody;
        }
        return true;
    }
    return false;
}

void Extractor::restart() {
    previous_ = {};
    current_ = {};
    bodies_.clear();
    effects_.restart();
}

std::optional<Motion> Extractor::motion(uint8_t slot) const {
    for (const Player& player : current_.players) {
        const auto body = std::ranges::find(bodies_, player.entity, &Body::entity);
        if (player.slot == slot && body != bodies_.end()) {
            return body->animator.motion();
        }
    }
    return std::nullopt;
}

nr::Result<uint32_t> Extractor::animate(const nr::World& world, nr::Entity player, uint32_t model) {
    Loaded& loaded = models_[model];
    if (!loaded.rig) {
        if (loaded.skeleton.joints.empty()) {
            return kNoBody;
        }
        nr::Result<Rig> rig = make_rig(loaded.skeleton, loaded.clips);
        if (!rig) {
            return std::unexpected(std::move(rig).error());
        }
        loaded.rig = std::move(*rig);
    }
    auto body = std::ranges::find(bodies_, player, &Body::entity);
    if (body != bodies_.end() && body->model != model) {
        bodies_.erase(body);
        body = bodies_.end();
    }
    if (body == bodies_.end()) {
        body = bodies_.insert(bodies_.end(),
                              {.entity = player, .model = model, .animator = Animator(*loaded.rig)});
    }
    body->animator.update(*loaded.rig, situation_of(world, player));
    return static_cast<uint32_t>(body - bodies_.begin());
}

nr::Result<void> Extractor::choose_capsule(Drawn& drawn, float radius, float half_height) {
    const bool straight = half_height > 0.f;
    drawn.size = nr::Vec3(straight ? 1.f : 2.f * radius);
    const nr::Result<uint32_t> model = straight ? capsule(radius, half_height) : sphere();
    if (!model) {
        return std::unexpected(model.error());
    }
    drawn.model = *model;
    return {};
}

nr::Result<void> Extractor::choose(Drawn& drawn, const nr::Visual& visual,
                                   const nr::physics::Collider* collider) {
    nr::Result<uint32_t> model = kNoModel;
    if (!visual.model.path.empty()) {
        drawn.size = nr::Vec3(1.f);
        model = file(visual.model);
    } else if (visual.shape == nr::VisualShape::Collider && collider != nullptr) {
        switch (collider->shape) {
        case nr::physics::Shape::Box:
            drawn.size = collider->half_extents * 2.f;
            model = box_shape();
            break;
        case nr::physics::Shape::Sphere:
            drawn.size = nr::Vec3(collider->radius * 2.f);
            model = sphere();
            break;
        case nr::physics::Shape::Capsule:
            return choose_capsule(drawn, collider->radius, collider->half_height);
        }
    } else if (visual.shape == nr::VisualShape::Capsule) {
        return choose_capsule(drawn, visual.size.x * 0.5f, (visual.size.y - visual.size.x) * 0.5f);
    } else {
        drawn.size = visual.size;
        model = visual.shape == nr::VisualShape::Sphere ? sphere() : box_shape();
    }
    if (!model) {
        return std::unexpected(model.error());
    }
    drawn.model = *model;
    return {};
}

nr::Result<void> Extractor::load_quality() {
    const nr::Result<std::string> text =
        nr::read_text(folders_.assets / nr::path_from_utf8(nr::assets::kQualityPath));
    if (!text) {
        return std::unexpected(text.error());
    }
    const nr::Result<nr::assets::QualityProfile> profile =
        nr::assets::read_quality(*text, nr::assets::kQualityPath);
    if (!profile) {
        return std::unexpected(profile.error());
    }
    quality_ = *profile;
    quality_loaded_ = true;
    return {};
}

nr::Result<void> Extractor::capture(const nr::World& world) {
    if (!quality_loaded_) {
        if (nr::Result<void> loaded = load_quality(); !loaded) {
            return loaded;
        }
    }
    std::swap(previous_, current_);
    current_.drawn.clear();
    current_.lamps.clear();
    current_.players.clear();
    // Whoever left. Before the others get their places in the list.
    std::erase_if(bodies_, [&](const Body& body) {
        return !world.registry.valid(body.entity) || !world.registry.all_of<PlayerControlled>(body.entity);
    });
    for (const auto [entity, visual, transform] : world.registry.view<nr::Visual, nr::Transform>().each()) {
        Drawn drawn{.entity = entity,
                    .transform = transform,
                    .tint = linear(visual.color),
                    .lamp = world.registry.all_of<nr::Light>(entity)};
        const auto* collider = world.registry.try_get<nr::physics::Collider>(entity);
        if (nr::Result<void> chosen = choose(drawn, visual, collider); !chosen) {
            return std::unexpected(
                std::move(chosen).error().with(std::format("drawing entity '{}'", world.name_of(entity))));
        }
        if (!visual.material.path.empty()) {
            const nr::Result<nr::render::MaterialId> chosen = material(visual.material);
            if (!chosen) {
                return std::unexpected(nr::Error(chosen.error())
                                           .with(std::format("drawing entity '{}'", world.name_of(entity))));
            }
            drawn.material = *chosen;
        }
        if (world.registry.all_of<PlayerControlled>(entity)) {
            const nr::Result<uint32_t> body = animate(world, entity, drawn.model);
            if (!body) {
                return std::unexpected(
                    nr::Error(body.error())
                        .with(std::format("animating entity '{}'", world.name_of(entity))));
            }
            drawn.body = *body;
        }
        current_.drawn.push_back(drawn);
    }
    for (const auto [entity, light, transform] : world.registry.view<nr::Light, nr::Transform>().each()) {
        current_.lamps.push_back({.entity = entity, .transform = transform, .light = light});
    }
    current_.environment.reset();
    for (const auto [entity, environment] : world.registry.view<nr::Environment>().each()) {
        if (current_.environment) {
            return nr::fail("a scene has one environment, and '{}' has another", world.name_of(entity));
        }
        current_.environment = environment;
    }
    for (const auto [entity, player, transform] :
         world.registry.view<PlayerControlled, nr::Transform>().each()) {
        current_.players.push_back({.entity = entity, .transform = transform, .slot = player.slot});
    }

    scene_cameras(world, cameras_);
    if (nr::Result<void> updated = effects_.update(world); !updated) {
        return updated;
    }

    before_.assign(before_.size(), kNowhere);
    for (size_t i = 0; i < previous_.drawn.size(); ++i) {
        const size_t index = entt::to_entity(previous_.drawn[i].entity);
        if (index >= before_.size()) {
            before_.resize(index + 1, kNowhere);
        }
        before_[index] = static_cast<uint32_t>(i);
    }
    return {};
}

void Extractor::extract(float alpha, nr::render::Frame& frame) const {
    frame.instances.clear();
    frame.joints.clear();
    for (const Drawn& now : current_.drawn) {
        const size_t index = entt::to_entity(now.entity);
        const uint32_t at = index < before_.size() ? before_[index] : kNowhere;
        // The index of a destroyed entity is reused, with another version.
        const bool existed = at != kNowhere && previous_.drawn[at].entity == now.entity;
        const nr::Transform transform =
            existed ? interpolate(previous_.drawn[at].transform, now.transform, alpha) : now.transform;
        const nr::Mat4 to_world = matrix(transform, now.size);
        const auto first_joint = static_cast<uint32_t>(frame.joints.size());
        uint32_t joint_count = 0;
        if (const std::optional<Rig>& rig = models_[now.model].rig; now.body != kNoBody && rig) {
            const nr::assets::Skeleton& skeleton = rig->skeleton;
            joint_count = static_cast<uint32_t>(skeleton.joints.size());
            std::array<nr::assets::JointPose, nr::assets::kMaxJoints> pose;
            std::array<nr::Mat4, nr::assets::kMaxJoints> places;
            bodies_[now.body].animator.pose(alpha, std::span(pose).first(joint_count));
            nr::assets::to_model(skeleton, std::span(pose).first(joint_count),
                                 std::span(places).first(joint_count));
            frame.joints.resize(first_joint + joint_count);
            nr::assets::to_skin(skeleton, std::span(places).first(joint_count),
                                std::span(frame.joints).subspan(first_joint));
        }
        for (const nr::render::Part& part : models_[now.model].parts) {
            frame.instances.push_back({.transform = to_world,
                                       .tint = now.tint,
                                       .mesh = part.mesh,
                                       .material = now.material.value_or(part.material),
                                       .shadow = !now.lamp,
                                       .first_joint = first_joint,
                                       .joint_count = joint_count});
        }
    }
    effects_.extract(alpha, frame.particles);
    const nr::render::Frame defaults;
    frame.sun = defaults.sun;
    frame.sky = defaults.sky;
    frame.exposure = defaults.exposure;
    if (current_.environment) {
        const nr::Environment& environment = *current_.environment;
        frame.sun = {.direction = environment.sun_direction,
                     .color = nr::Vec3(linear(environment.sun_color)) * environment.sun_strength,
                     .ambient = nr::Vec3(linear(environment.ambient_color)) * environment.ambient_strength};
        frame.sky = nr::Vec3(linear(environment.sky_color));
        frame.exposure = environment.exposure;
    }
    frame.lights.clear();
    for (size_t i = 0; i < current_.lamps.size(); ++i) {
        const Lamp& now = current_.lamps[i];
        // Almost always in the same place of the list.
        const Lamp* before = i < previous_.lamps.size() && previous_.lamps[i].entity == now.entity
                                 ? &previous_.lamps[i]
                                 : nullptr;
        if (before == nullptr) {
            const auto found = std::ranges::find(previous_.lamps, now.entity, &Lamp::entity);
            before = found != previous_.lamps.end() ? &*found : nullptr;
        }
        frame.lights.push_back(lamp(now.light, before != nullptr
                                                   ? interpolate(before->transform, now.transform, alpha)
                                                   : now.transform));
    }
}

void scene_cameras(const nr::World& world, std::vector<NamedCamera>& out) {
    out.clear();
    for (const auto [entity, viewpoint, transform] :
         world.registry.view<nr::Viewpoint, nr::Transform>().each()) {
        nr::render::Camera camera = nr::render::look_from(transform.position, viewpoint.target);
        camera.fov_y = nr::deg_to_rad(viewpoint.fov_y_deg);
        out.push_back({.name = std::string(world.name_of(entity)), .camera = camera});
    }
    std::ranges::sort(out, {}, &NamedCamera::name);
}

nr::render::Camera default_camera(std::span<const NamedCamera> cameras) {
    return cameras.empty() ? nr::render::look_from({0.f, 8.f, 16.f}, nr::Vec3(0.f)) : cameras.front().camera;
}

nr::Result<nr::render::Camera> Extractor::camera(std::string_view name) const {
    if (name.empty()) {
        return default_camera(cameras_);
    }
    std::string known;
    for (const NamedCamera& camera : cameras_) {
        if (camera.name == name) {
            return camera.camera;
        }
        known += (known.empty() ? "" : ", ") + camera.name;
    }
    return nr::fail("no entity named '{}' has a viewpoint; cameras of the scene: {}", name,
                    known.empty() ? "none" : known);
}

std::optional<Box> Extractor::box(nr::Entity entity) const {
    const auto drawn = std::ranges::find(current_.drawn, entity, &Drawn::entity);
    if (drawn == current_.drawn.end()) {
        return std::nullopt;
    }
    const Loaded& model = models_[drawn->model];
    return Box{.to_world = matrix(drawn->transform, drawn->size), .low = model.low, .high = model.high};
}

nr::Result<nr::Transform> Extractor::player(uint8_t slot, float alpha) const {
    for (const Player& now : current_.players) {
        if (now.slot != slot) {
            continue;
        }
        for (const Player& before : previous_.players) {
            if (before.entity == now.entity) {
                return interpolate(before.transform, now.transform, alpha);
            }
        }
        return now.transform;
    }
    return nr::fail("no entity is controlled by player slot {}", slot);
}

} // namespace game
