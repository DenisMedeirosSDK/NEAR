#include "game/present/extract.h"

#include "core/file.h"
#include "core/hash.h"
#include "game/sim/components.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace game {

namespace {

constexpr uint32_t kNowhere = UINT32_MAX;

nr::Vec4 linear(const nr::Vec3& srgb) {
    const auto channel = [](float c) {
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return {channel(srgb.x), channel(srgb.y), channel(srgb.z), 1.f};
}

nr::Mat4 matrix(const nr::Transform& transform, const nr::Vec3& size) {
    nr::Mat4 m = glm::mat4_cast(transform.rotation);
    m[0] *= transform.scale.x * size.x;
    m[1] *= transform.scale.y * size.y;
    m[2] *= transform.scale.z * size.z;
    m[3] = nr::Vec4(transform.position, 1.f);
    return m;
}

} // namespace

nr::Transform interpolate(const nr::Transform& from, const nr::Transform& to, float alpha) {
    return {.position = glm::mix(from.position, to.position, alpha),
            .rotation = glm::slerp(from.rotation, to.rotation, alpha),
            .scale = glm::mix(from.scale, to.scale, alpha)};
}

nr::Result<uint32_t> Extractor::load(std::string_view name, const nr::assets::Model& model) {
    nr::Result<std::vector<nr::render::Part>> parts = load_model_(name, model);
    if (!parts) {
        return std::unexpected(std::move(parts).error());
    }
    models_.push_back(std::move(*parts));
    return static_cast<uint32_t>(models_.size() - 1);
}

nr::Result<uint32_t> Extractor::load_shape(std::string_view name, nr::assets::MeshData mesh) {
    nr::assets::Model model;
    model.parts.push_back({.mesh = std::move(mesh)});
    return load(name, model);
}

nr::Result<uint32_t> Extractor::box() {
    if (box_ == kNoModel) {
        const nr::Result<uint32_t> loaded = load_shape("box", nr::assets::make_box(nr::Vec3(0.5f)));
        if (!loaded) {
            return loaded;
        }
        box_ = *loaded;
    }
    return box_;
}

nr::Result<uint32_t> Extractor::sphere() {
    if (sphere_ == kNoModel) {
        const nr::Result<uint32_t> loaded = load_shape("sphere", nr::assets::make_sphere(0.5f));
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
                                                   nr::assets::make_capsule(radius, half_height));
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
    const nr::Result<nr::assets::Model> model =
        nr::assets::read_gltf(assets_ / nr::path_from_utf8(asset.path));
    if (!model) {
        return std::unexpected(model.error());
    }
    const nr::Result<uint32_t> loaded = load(asset.path, *model);
    if (loaded) {
        files_.emplace(key, *loaded);
    }
    return loaded;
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
            model = box();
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
        model = visual.shape == nr::VisualShape::Sphere ? sphere() : box();
    }
    if (!model) {
        return std::unexpected(model.error());
    }
    drawn.model = *model;
    return {};
}

nr::Result<void> Extractor::capture(const nr::World& world) {
    std::swap(previous_, current_);
    current_.drawn.clear();
    current_.players.clear();
    for (const auto [entity, visual, transform] : world.registry.view<nr::Visual, nr::Transform>().each()) {
        Drawn drawn{.entity = entity, .transform = transform, .tint = linear(visual.color)};
        const auto* collider = world.registry.try_get<nr::physics::Collider>(entity);
        if (nr::Result<void> chosen = choose(drawn, visual, collider); !chosen) {
            return std::unexpected(
                std::move(chosen).error().with(std::format("drawing entity '{}'", world.name_of(entity))));
        }
        current_.drawn.push_back(drawn);
    }
    for (const auto [entity, player, transform] :
         world.registry.view<PlayerControlled, nr::Transform>().each()) {
        current_.players.push_back({.entity = entity, .transform = transform, .slot = player.slot});
    }

    cameras_.clear();
    for (const auto [entity, viewpoint, transform] :
         world.registry.view<nr::Viewpoint, nr::Transform>().each()) {
        nr::render::Camera camera = nr::render::look_from(transform.position, viewpoint.target);
        camera.fov_y = nr::deg_to_rad(viewpoint.fov_y_deg);
        cameras_.push_back({.name = std::string(world.name_of(entity)), .camera = camera});
    }
    std::ranges::sort(cameras_, {}, &NamedCamera::name);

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
    for (const Drawn& now : current_.drawn) {
        const size_t index = entt::to_entity(now.entity);
        const uint32_t at = index < before_.size() ? before_[index] : kNowhere;
        // The index of a destroyed entity is reused, with another version.
        const bool existed = at != kNowhere && previous_.drawn[at].entity == now.entity;
        const nr::Transform transform =
            existed ? interpolate(previous_.drawn[at].transform, now.transform, alpha) : now.transform;
        const nr::Mat4 to_world = matrix(transform, now.size);
        for (const nr::render::Part& part : models_[now.model]) {
            frame.instances.push_back(
                {.transform = to_world, .tint = now.tint, .mesh = part.mesh, .material = part.material});
        }
    }
}

nr::Result<nr::render::Camera> Extractor::camera(std::string_view name) const {
    if (name.empty()) {
        return cameras_.empty() ? nr::render::look_from({0.f, 8.f, 16.f}, nr::Vec3(0.f))
                                : cameras_.front().camera;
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

nr::Result<nr::render::Camera> Extractor::follow(uint8_t slot, float alpha) const {
    for (const Player& now : current_.players) {
        if (now.slot != slot) {
            continue;
        }
        nr::Transform transform = now.transform;
        for (const Player& before : previous_.players) {
            if (before.entity == now.entity) {
                transform = interpolate(before.transform, now.transform, alpha);
            }
        }
        const nr::Vec3 back = transform.rotation * nr::Vec3(0.f, 0.f, 1.f);
        const nr::Vec3 head = transform.position + nr::Vec3(0.f, 0.8f, 0.f);
        return nr::render::look_from(head + back * 5.f + nr::Vec3(0.f, 1.6f, 0.f), head - back * 2.f);
    }
    return nr::fail("no entity is controlled by player slot {}", slot);
}

} // namespace game
