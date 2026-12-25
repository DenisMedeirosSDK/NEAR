#pragma once

// Copies what is drawn out of the World, interpolating between its last two ticks. The renderer gets a Frame
// and never sees the World; the World never knows it is being watched.

#include "assets/model.h"
#include "assets/quality.h"
#include "assets/texture.h"
#include "game/present/animation.h"
#include "game/present/effects.h"
#include "physics/components.h"
#include "render/frame.h"
#include "render/renderer.h"
#include "sim/world.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace game {

// How the extraction loads what it draws: the renderer, or a fake in tests.
struct Loader {
    std::function<nr::Result<std::vector<nr::render::Part>>(std::string_view, const nr::assets::Model&)>
        model;
    std::function<nr::Result<nr::render::TextureId>(std::string_view, const nr::assets::Texture&)> texture;
    std::function<nr::Result<nr::render::MaterialId>(const nr::render::Material&)> material;
    // Only for Extractor::reload.
    std::function<nr::Result<void>(nr::render::TextureId, std::string_view, const nr::assets::Texture&)>
        replace_texture;
    std::function<nr::Result<void>(nr::render::MaterialId, const nr::render::Material&)> replace_material;
    std::function<void(std::span<const nr::render::Part>)> remove_model;
};

// The renderer must stay where it is, and outlive the loader.
Loader loader_for(nr::render::Renderer& renderer);

// Where assets are read from.
struct Folders {
    std::filesystem::path assets; // materials
    std::filesystem::path cooked; // models and textures, where near cook puts them
};

// Around what is drawn of an entity, in the space of its model.
struct Box {
    nr::Mat4 to_world{1.f};
    nr::Vec3 low{0.f};
    nr::Vec3 high{0.f};
};

struct NamedCamera {
    std::string name;
    nr::render::Camera camera;
};

// The viewpoints of the scene, by name. Replaces `out`.
void scene_cameras(const nr::World& world, std::vector<NamedCamera>& out);
// The first of them; when there is none, a camera that looks at the origin from above.
nr::render::Camera default_camera(std::span<const NamedCamera> cameras);

class Extractor {
public:
    Extractor(Loader loader, Folders folders)
        : loader_(std::move(loader))
        , folders_(std::move(folders))
        , effects_(folders_.assets) {}

    // After loading and after every tick. The state before it becomes the start of the interpolation. Loads
    // models and materials seen for the first time, and fails when one cannot be loaded.
    nr::Result<void> capture(const nr::World& world);

    // The file of an asset changed: reads it again and draws with it from the next extract() on. False when
    // nothing drawn so far uses it. When the new one is not valid, the old one stays.
    nr::Result<bool> reload(const std::string& path);

    // What assets/config/quality.json gives to each number of views. Of the last capture().
    const nr::assets::Quality& quality(size_t views) const { return quality_.of(views); }

    // The next capture() is of another World.
    void restart();

    // What the body of a player does; none when its model does not move.
    std::optional<Motion> motion(uint8_t slot) const;

    // The last two captures mixed: alpha 0 is the one before, 1 the last. What did not exist before appears
    // where it is. Replaces frame.instances, joints, lights, particles, sun, sky and exposure.
    void extract(float alpha, nr::render::Frame& frame) const;

    // A Viewpoint by entity name, or the scene's default when empty. When the scene has none, a camera that
    // looks at the origin from above; an unknown name is an error that lists the ones that exist.
    nr::Result<nr::render::Camera> camera(std::string_view name = {}) const;

    // Where an entity is, and how large: for tools. Of the last capture(); none when it is not drawn. A model
    // that moves has the box of how it was made.
    std::optional<Box> box(nr::Entity entity) const;

    // Where the entity of a player is drawn, for the camera that follows it. Error when the slot has none.
    nr::Result<nr::Transform> player(uint8_t slot, float alpha) const;

private:
    nr::Result<void> load_quality();

    static constexpr uint32_t kNoModel = UINT32_MAX;
    static constexpr uint32_t kNoBody = UINT32_MAX;

    struct Loaded {
        std::vector<nr::render::Part> parts;
        nr::Vec3 low{0.f}; // the box around every part
        nr::Vec3 high{0.f};
        // Of a model that moves, until a player uses it.
        nr::assets::Skeleton skeleton;
        std::vector<nr::assets::Clip> clips;
        std::optional<Rig> rig;
    };

    // The movement of one player.
    struct Body {
        nr::Entity entity = nr::kNoEntity;
        uint32_t model = kNoModel;
        Animator animator;
    };

    struct Drawn {
        nr::Entity entity = nr::kNoEntity;
        nr::Transform transform;
        nr::Vec3 size{1.f}; // of the model, inside the transform
        nr::Vec4 tint{1.f};
        uint32_t model = kNoModel;
        std::optional<nr::render::MaterialId> material; // instead of the model's
        bool lamp = false;                              // it does not hide its own light
        uint32_t body = kNoBody;                        // in bodies_
    };

    struct Lamp {
        nr::Entity entity = nr::kNoEntity;
        nr::Transform transform;
        nr::Light light;
    };

    struct Player {
        nr::Entity entity = nr::kNoEntity;
        nr::Transform transform;
        uint8_t slot = 0;
    };

    struct State {
        std::vector<Drawn> drawn;
        std::vector<Lamp> lamps;
        std::optional<nr::Environment> environment;
        std::vector<Player> players;
    };

    struct Capsule {
        float radius = 0.f;
        float half_height = 0.f;
        uint32_t model = kNoModel;
    };

    // Moves the body of a player one tick, starting it when it is new.
    nr::Result<uint32_t> animate(const nr::World& world, nr::Entity player, uint32_t model);
    nr::Result<uint32_t> load(std::string_view name, const nr::assets::Model& model);
    nr::Result<uint32_t> load_shape(std::string_view name, nr::assets::Mesh mesh);
    nr::Result<uint32_t> box_shape();
    nr::Result<uint32_t> sphere();
    nr::Result<uint32_t> capsule(float radius, float half_height);
    nr::Result<uint32_t> file(const nr::AssetRef& asset);
    nr::Result<nr::render::TextureId> texture(const std::string& path);
    nr::Result<nr::render::Material> read_material(const std::string& path);
    nr::Result<nr::render::MaterialId> material(const nr::AssetRef& asset);
    // Decides the model and the size.
    nr::Result<void> choose(Drawn& drawn, const nr::Visual& visual, const nr::physics::Collider* collider);
    nr::Result<void> choose_capsule(Drawn& drawn, float radius, float half_height);

    Loader loader_;
    nr::assets::QualityProfile quality_;
    bool quality_loaded_ = false;
    Folders folders_;
    Effects effects_;
    std::vector<Loaded> models_;
    std::vector<Body> bodies_;
    // By the hash of the path, so no string is compared in a tick. Only looked up, never iterated.
    std::unordered_map<uint64_t, uint32_t> files_;
    std::unordered_map<uint64_t, nr::render::TextureId> textures_;
    std::unordered_map<uint64_t, nr::render::MaterialId> materials_;
    uint32_t box_ = kNoModel;
    uint32_t sphere_ = kNoModel;
    std::vector<Capsule> capsules_; // one mesh per size, since scaling one would flatten its ends
    State previous_;
    State current_;
    std::vector<NamedCamera> cameras_; // by name
    // Where each entity is in previous_.drawn, by the entity's index; kNowhere for the others.
    std::vector<uint32_t> before_;
};

} // namespace game
