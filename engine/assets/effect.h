#pragma once

// Particle effects written by hand: assets/effects/*.json. What happens in the game starts one
// (assets/config/effects.json), and an entity with an `emitter` has one all the time.
//
//   {"version": 1, "emitters": [{"count": 12, "speed": 3, "gravity": 9.8, "life": 0.6, "size": 0.05}]}

#include "core/error.h"
#include "core/math.h"
#include "data/reflect.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace nr::assets {

// Soft is a puff without an edge, Disc has one, and Paper is a square that tumbles.
enum class ParticleShape : uint8_t { Soft, Disc, Paper };
NR_ENUM(ParticleShape, Soft, Disc, Paper)

// Where particles come from, and what becomes of each. A `_spread` is how far from the number each one may
// be, as a fraction: 0.2 is 20% more or less.
struct ParticleEmitter {
    ParticleShape shape = ParticleShape::Soft;
    uint32_t count = 0;  // all at once, at the start
    float rate = 0.f;    // and per second, from then on
    float seconds = 0.f; // how long `rate` goes on after something happened; an entity's never ends
    Vec3 offset{0.f};    // meters from the entity
    Vec3 area{0.f};      // appear anywhere this far from there, on each axis
    Vec3 direction{0.f, 1.f, 0.f};
    float angle_deg = 360.f; // the whole width of the cone around it; 360 is every direction
    float speed = 0.f;       // meters per second
    float speed_spread = 0.f;
    float gravity = 0.f; // meters per second, per second, down; negative rises, like smoke
    float drag = 0.f;    // the share of the speed that the air takes per second
    float life = 1.f;    // seconds
    float life_spread = 0.f;
    float size = 0.1f; // meters across
    float size_spread = 0.f;
    float grow = 1.f;          // how many times that size at the end
    float stretch = 0.f;       // longer in the direction it moves, by what it moves in so many seconds
    float spin_deg = 0.f;      // turns up to so much per second, to either side
    std::vector<Vec3> colors;  // sRGB, 0..1; each particle has one of them. None is white
    bool entity_color = false; // also multiplied by the color of the entity's visual, as of a player
    float opacity = 1.f;
    float fade_in = 0.f;   // the share of its life until it is whole
    float fade_out = 0.5f; // and the one in which it disappears
    float glow = 0.f;      // 0 covers what is behind, 1 only adds light to it, like fire
    // 0 is lit by the scene, like dust. Above, it shines by itself, and the scene does not light it.
    float strength = 0.f;
};
NR_REFLECT(ParticleEmitter, shape, count, rate, seconds, offset, area, direction, angle_deg, speed,
           speed_spread, gravity, drag, life, life_spread, size, size_spread, grow, stretch, spin_deg, colors,
           entity_color, opacity, fade_in, fade_out, glow, strength)
Result<void> nr_validate(const ParticleEmitter& emitter);

inline constexpr size_t kMaxEmitters = 4;

struct Effect {
    uint32_t version = 0;
    std::vector<ParticleEmitter> emitters; // from 1 to kMaxEmitters, all at the same time
};
NR_REFLECT(Effect, version, emitters)
Result<void> nr_validate(const Effect& effect);

// `source` names the text in errors.
Result<Effect> read_effect(std::string_view text, std::string_view source);
// "effects/dust.json", in the folder `assets`.
Result<Effect> load_effect(const std::filesystem::path& assets, std::string_view path);

// The text in canonical form.
Result<std::string> format_effect(std::string_view text, std::string_view source);

} // namespace nr::assets
