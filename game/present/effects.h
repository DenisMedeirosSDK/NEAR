#pragma once

// The particles of the game: what happens in the simulation and the entities with an `emitter` start them
// (assets/config/effects.json, assets/effects/), and nothing here goes back to the simulation. Each particle
// is only where and when it began: where it is now is a formula, so any moment between two ticks can be
// drawn.

#include "assets/effect.h"
#include "game/config/effects.h"
#include "render/frame.h"
#include "sim/rng.h"
#include "sim/world.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace game {

// More than this at the same time do not appear, and the log says so.
inline constexpr size_t kMaxParticles = 20'000;

class Effects {
public:
    explicit Effects(std::filesystem::path assets)
        : assets_(std::move(assets)) {}

    // After loading and after every tick. Reads the files the first time they are needed, and fails when one
    // is not valid.
    nr::Result<void> update(const nr::World& world);

    // Between the last two ticks: alpha 0 is the one before, 1 the last. Replaces `out`.
    void extract(float alpha, std::vector<nr::render::Particle>& out) const;

    // A file changed: reads it again. False when nothing uses it. When the new one is not valid, the old one
    // stays.
    nr::Result<bool> reload(std::string_view path);

    // The next update() is of another World.
    void restart();

private:
    static constexpr uint32_t kNoEffect = UINT32_MAX;

    // One place where particles come from.
    struct Source {
        nr::Entity entity = nr::kNoEntity;
        uint32_t effect = 0; // in effects_
        bool scene = false;  // an Emitter of the scene, instead of something that happened
        bool seen = false;   // in this tick
        nr::Vec3 position{0.f};
        nr::Vec3 color{1.f};
        double began = 0.0;
        std::array<float, nr::assets::kMaxEmitters> owed{}; // of a particle, by emitter
    };

    struct Particle {
        nr::Vec3 from{0.f};
        nr::Vec3 velocity{0.f};
        nr::Vec3 color{1.f}; // linear
        float size = 0.f;
        float angle = 0.f;
        float spin = 0.f;
        float rank = 0.f;
        float life = 0.f;
        double born = 0.0;
        uint32_t effect = 0;
        uint32_t emitter = 0;
    };

    nr::Result<void> load_book();
    nr::Result<uint32_t> find(const std::string& path);
    nr::Result<void> start(const nr::World& world, const std::string& path, nr::Entity entity);
    // What the source gives from `before` to `now`, at the start or later.
    void emit(Source& source, const nr::Vec3& before, bool first);
    void add(const Source& source, uint32_t emitter, const nr::Vec3& position, double born);

    std::filesystem::path assets_;
    std::optional<EffectBook> book_;
    std::vector<nr::assets::Effect> effects_;
    std::unordered_map<uint64_t, uint32_t> files_; // by the hash of the path; only looked up
    std::vector<Source> sources_;
    std::vector<Particle> particles_;
    nr::Rng rng_{1}; // of its own: the one of the World belongs to the simulation
    std::optional<uint64_t> tick_;
    bool full_ = false;
};

} // namespace game
