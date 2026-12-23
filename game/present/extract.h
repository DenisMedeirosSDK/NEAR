#pragma once

// Copies what is drawn out of the World, interpolating between its last two ticks. The renderer gets a Frame
// and never sees the World; the World never knows it is being watched.

#include "assets/model.h"
#include "physics/components.h"
#include "render/frame.h"
#include "sim/world.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace game {

// How the extraction loads what it draws: Renderer::add_model, or a fake in tests.
using ModelLoader =
    std::function<nr::Result<std::vector<nr::render::Part>>(std::string_view, const nr::assets::Model&)>;

class Extractor {
public:
    // `assets` is the folder the paths of models are relative to.
    Extractor(ModelLoader load_model, std::filesystem::path assets)
        : load_model_(std::move(load_model))
        , assets_(std::move(assets)) {}

    // After loading and after every tick. The state before it becomes the start of the interpolation. Loads
    // models seen for the first time, and fails when one cannot be loaded.
    nr::Result<void> capture(const nr::World& world);

    // The last two captures mixed: alpha 0 is the one before, 1 the last. What did not exist before appears
    // where it is. Replaces frame.instances.
    void extract(float alpha, nr::render::Frame& frame) const;

    // A Viewpoint by entity name, or the scene's default when empty. When the scene has none, a camera that
    // looks at the origin from above; an unknown name is an error that lists the ones that exist.
    nr::Result<nr::render::Camera> camera(std::string_view name = {}) const;

    // Behind and above the player's entity, looking where it faces. Error when the slot has no entity.
    nr::Result<nr::render::Camera> follow(uint8_t slot, float alpha) const;

private:
    static constexpr uint32_t kNoModel = UINT32_MAX;

    struct Drawn {
        nr::Entity entity = nr::kNoEntity;
        nr::Transform transform;
        nr::Vec3 size{1.f}; // of the model, inside the transform
        nr::Vec4 tint{1.f};
        uint32_t model = kNoModel;
    };

    struct Player {
        nr::Entity entity = nr::kNoEntity;
        nr::Transform transform;
        uint8_t slot = 0;
    };

    struct State {
        std::vector<Drawn> drawn;
        std::vector<Player> players;
    };

    struct Capsule {
        float radius = 0.f;
        float half_height = 0.f;
        uint32_t model = kNoModel;
    };

    struct NamedCamera {
        std::string name;
        nr::render::Camera camera;
    };

    nr::Result<uint32_t> load(std::string_view name, const nr::assets::Model& model);
    nr::Result<uint32_t> load_shape(std::string_view name, nr::assets::MeshData mesh);
    nr::Result<uint32_t> box();
    nr::Result<uint32_t> sphere();
    nr::Result<uint32_t> capsule(float radius, float half_height);
    nr::Result<uint32_t> file(const nr::AssetRef& asset);
    // Decides the model and the size.
    nr::Result<void> choose(Drawn& drawn, const nr::Visual& visual, const nr::physics::Collider* collider);
    nr::Result<void> choose_capsule(Drawn& drawn, float radius, float half_height);

    ModelLoader load_model_;
    std::filesystem::path assets_;
    std::vector<std::vector<nr::render::Part>> models_;
    // By the hash of the path, so no string is compared in a tick. Only looked up, never iterated.
    std::unordered_map<uint64_t, uint32_t> files_;
    uint32_t box_ = kNoModel;
    uint32_t sphere_ = kNoModel;
    std::vector<Capsule> capsules_; // one mesh per size, since scaling one would flatten its ends
    State previous_;
    State current_;
    std::vector<NamedCamera> cameras_; // by name
    // Where each entity is in previous_.drawn, by the entity's index; kNowhere for the others.
    std::vector<uint32_t> before_;
};

// Position and scale move in a straight line, and the rotation takes the short way.
nr::Transform interpolate(const nr::Transform& from, const nr::Transform& to, float alpha);

} // namespace game
