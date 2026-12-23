#pragma once

// Copies what is drawn out of the World, interpolating between its last two ticks. The renderer gets a Frame
// and never sees the World; the World never knows it is being watched.

#include "render/frame.h"
#include "sim/world.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace game {

// How the extraction loads the meshes it needs: Renderer::add_mesh, or a fake in tests.
using MeshLoader =
    std::function<nr::Result<nr::render::MeshId>(std::string_view, const nr::render::MeshData&)>;

class Extractor {
public:
    explicit Extractor(MeshLoader load_mesh)
        : load_mesh_(std::move(load_mesh)) {}

    // After loading and after every tick. The state before it becomes the start of the interpolation.
    void capture(const nr::World& world);

    // The last two captures mixed: alpha 0 is the one before, 1 the last. What did not exist before appears
    // where it is. Replaces frame.instances.
    void extract(float alpha, nr::render::Frame& frame) const;

    // A Viewpoint by entity name, or the scene's default when empty. When the scene has none, a camera that
    // looks at the origin from above; an unknown name is an error that lists the ones that exist.
    nr::Result<nr::render::Camera> camera(std::string_view name = {}) const;

    // Behind and above the player's entity, looking where it faces. Error when the slot has no entity.
    nr::Result<nr::render::Camera> follow(uint8_t slot, float alpha) const;

private:
    struct Drawn {
        nr::Entity entity = nr::kNoEntity;
        nr::Transform transform;
        nr::Vec3 size{1.f}; // of the mesh, inside the transform
        nr::Vec4 tint{1.f};
        nr::render::MeshId mesh;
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
        nr::render::MeshId mesh;
    };

    struct NamedCamera {
        std::string name;
        nr::render::Camera camera;
    };

    nr::render::MeshId load(std::string_view name, const nr::render::MeshData& mesh) const;
    nr::render::MeshId box();
    nr::render::MeshId sphere();
    nr::render::MeshId capsule(float radius, float half_height);
    void add_capsule(Drawn& drawn, float radius, float half_height);

    MeshLoader load_mesh_;
    nr::render::MeshId box_;
    nr::render::MeshId sphere_;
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
