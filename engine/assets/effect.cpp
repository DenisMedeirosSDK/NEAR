#include "assets/effect.h"

#include "core/file.h"
#include "data/serialize.h"

namespace nr::assets {

namespace {

struct Range {
    std::string_view name;
    float value;
    float lowest;
    float highest;
};

} // namespace

Result<void> nr_validate(const ParticleEmitter& emitter) {
    if (emitter.count == 0 && emitter.rate <= 0.f) {
        return fail("an emitter needs a count, for all at once, or a rate, for so many per second");
    }
    if (emitter.count > 1000) {
        return fail("count goes up to 1000, got {}", emitter.count);
    }
    for (const Range& range :
         {Range{"rate", emitter.rate, 0.f, 2000.f}, Range{"seconds", emitter.seconds, 0.f, 60.f},
          Range{"angle_deg", emitter.angle_deg, 0.f, 360.f}, Range{"speed", emitter.speed, 0.f, 100.f},
          Range{"speed_spread", emitter.speed_spread, 0.f, 1.f},
          Range{"gravity", emitter.gravity, -100.f, 100.f}, Range{"drag", emitter.drag, 0.f, 100.f},
          Range{"life", emitter.life, 0.02f, 30.f}, Range{"life_spread", emitter.life_spread, 0.f, 0.9f},
          Range{"size", emitter.size, 0.001f, 20.f}, Range{"size_spread", emitter.size_spread, 0.f, 0.9f},
          Range{"grow", emitter.grow, 0.f, 50.f}, Range{"stretch", emitter.stretch, 0.f, 1.f},
          Range{"spin_deg", emitter.spin_deg, 0.f, 3600.f}, Range{"opacity", emitter.opacity, 0.f, 1.f},
          Range{"fade_in", emitter.fade_in, 0.f, 1.f}, Range{"fade_out", emitter.fade_out, 0.f, 1.f},
          Range{"glow", emitter.glow, 0.f, 1.f}, Range{"strength", emitter.strength, 0.f, 1000.f}}) {
        if (!(range.value >= range.lowest && range.value <= range.highest)) {
            return fail("{} goes from {} to {}, got {}", range.name, range.lowest, range.highest,
                        range.value);
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (!(emitter.area[i] >= 0.f && emitter.area[i] <= 100.f)) {
            return fail("area goes from 0 to 100 meters on each axis, got {}", emitter.area[i]);
        }
    }
    if (!(glm::length(emitter.direction) > 1e-3f)) {
        return fail("direction has no length");
    }
    for (const Vec3& color : emitter.colors) {
        for (int i = 0; i < 3; ++i) {
            if (!(color[i] >= 0.f && color[i] <= 1.f)) {
                return fail("colors go from 0 to 1 in each channel; use strength for more");
            }
        }
    }
    return {};
}

Result<void> nr_validate(const Effect& effect) {
    if (effect.version != 1) {
        return fail("version is {}; this build reads version 1", effect.version);
    }
    if (effect.emitters.empty() || effect.emitters.size() > kMaxEmitters) {
        return fail("an effect has from 1 to {} emitters, got {}", kMaxEmitters, effect.emitters.size());
    }
    return {};
}

Result<Effect> read_effect(std::string_view text, std::string_view source) {
    Effect effect;
    if (Result<void> read = data::read_text(text, source, effect); !read) {
        return std::unexpected(std::move(read).error());
    }
    return effect;
}

Result<Effect> load_effect(const std::filesystem::path& assets, std::string_view path) {
    const Result<std::string> text = read_text(assets / path_from_utf8(path));
    if (!text) {
        return std::unexpected(text.error());
    }
    return read_effect(*text, path);
}

Result<std::string> format_effect(std::string_view text, std::string_view source) {
    const Result<Effect> effect = read_effect(text, source);
    if (!effect) {
        return std::unexpected(effect.error());
    }
    // Only what differs from the defaults, as in scenes.
    const Effect defaults;
    return json::write(data::write(*effect, &defaults));
}

} // namespace nr::assets
