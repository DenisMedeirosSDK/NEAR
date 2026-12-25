#include "game/present/effects.h"

#include "core/file.h"
#include "core/hash.h"
#include "core/log.h"
#include "game/present/color.h"
#include "game/sim/events.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace game {

namespace {

double seconds_at(uint64_t tick) {
    return static_cast<double>(tick) * nr::kTickSeconds;
}

// Anywhere in a cone around `axis`, all directions alike.
nr::Vec3 in_cone(nr::Rng& rng, const nr::Vec3& axis, float angle_deg) {
    const float lowest = std::cos(nr::deg_to_rad(angle_deg * 0.5f));
    const float height = rng.range(lowest, 1.f);
    const float around = rng.range(0.f, 2.f * nr::kPi);
    const float width = std::sqrt(std::max(0.f, 1.f - height * height));
    const nr::Vec3 forward = glm::normalize(axis);
    const nr::Vec3 right =
        glm::normalize(glm::cross(std::abs(forward.y) < 0.9f ? nr::kUp : nr::kRight, forward));
    return forward * height +
           (right * std::cos(around) + glm::cross(forward, right) * std::sin(around)) * width;
}

// Anywhere in a ball.
nr::Vec3 in_ball(nr::Rng& rng) {
    const float distance = std::cbrt(rng.next_float());
    return in_cone(rng, nr::kUp, 360.f) * distance;
}

float spread(nr::Rng& rng, float value, float share) {
    return value * (1.f + rng.range(-1.f, 1.f) * share);
}

} // namespace

nr::Result<void> Effects::load_book() {
    const nr::Result<std::string> text = nr::read_text(assets_ / nr::path_from_utf8(kEffectsPath));
    if (!text) {
        return std::unexpected(text.error());
    }
    nr::Result<EffectBook> book = read_effect_book(assets_, *text, kEffectsPath);
    if (!book) {
        return std::unexpected(std::move(book).error());
    }
    // Now, and not when something happens: a file with a mistake is said at once.
    for (const std::string* path : effects_of(*book)) {
        if (!path->empty()) {
            if (const nr::Result<uint32_t> effect = find(*path); !effect) {
                return std::unexpected(effect.error());
            }
        }
    }
    book_ = std::move(*book);
    return {};
}

nr::Result<uint32_t> Effects::find(const std::string& path) {
    const uint64_t key = nr::hash_string(path);
    if (const auto known = files_.find(key); known != files_.end()) {
        return known->second;
    }
    nr::Result<nr::assets::Effect> effect = nr::assets::load_effect(assets_, path);
    if (!effect) {
        return std::unexpected(std::move(effect).error());
    }
    effects_.push_back(std::move(*effect));
    const auto index = static_cast<uint32_t>(effects_.size() - 1);
    files_.emplace(key, index);
    return index;
}

nr::Result<bool> Effects::reload(std::string_view path) {
    if (path == kEffectsPath) {
        return load_book().transform([] { return true; });
    }
    const auto known = files_.find(nr::hash_string(path));
    if (known == files_.end()) {
        return false;
    }
    nr::Result<nr::assets::Effect> effect = nr::assets::load_effect(assets_, path);
    if (!effect) {
        return std::unexpected(std::move(effect).error());
    }
    effects_[known->second] = std::move(*effect);
    // The ones in the air were made with numbers that are gone.
    std::erase_if(particles_, [&](const Particle& particle) { return particle.effect == known->second; });
    return true;
}

void Effects::restart() {
    sources_.clear();
    particles_.clear();
    rng_ = nr::Rng(1);
    tick_.reset();
}

void Effects::add(const Source& source, uint32_t emitter, const nr::Vec3& position, double born) {
    if (particles_.size() >= kMaxParticles) {
        if (!full_) {
            nr::log::warn("effects", "more than {} particles at the same time; the others do not appear",
                          kMaxParticles);
            full_ = true;
        }
        return;
    }
    const nr::assets::ParticleEmitter& how = effects_[source.effect].emitters[emitter];
    nr::Vec3 color = how.entity_color ? source.color : nr::Vec3(1.f);
    if (!how.colors.empty()) {
        const auto last = static_cast<int32_t>(how.colors.size()) - 1;
        color *= to_linear(how.colors[static_cast<size_t>(rng_.range(0, last))]);
    }
    // One at a time: the order in which the arguments of a call are evaluated is up to the compiler.
    Particle particle{.from = position + how.offset + how.area * in_ball(rng_), .color = color};
    particle.velocity = in_cone(rng_, how.direction, how.angle_deg);
    particle.velocity *= spread(rng_, how.speed, how.speed_spread);
    particle.size = spread(rng_, how.size, how.size_spread);
    particle.angle = rng_.range(0.f, 2.f * nr::kPi);
    particle.spin = nr::deg_to_rad(how.spin_deg) * rng_.range(-1.f, 1.f);
    particle.rank = rng_.next_float();
    particle.life = spread(rng_, how.life, how.life_spread);
    particle.born = born;
    particle.effect = source.effect;
    particle.emitter = emitter;
    particles_.push_back(particle);
}

void Effects::emit(Source& source, const nr::Vec3& before, bool first) {
    const double now = seconds_at(*tick_);
    const auto& emitters = effects_[source.effect].emitters;
    for (uint32_t i = 0; i < emitters.size(); ++i) {
        const nr::assets::ParticleEmitter& how = emitters[i];
        if (first) {
            for (uint32_t k = 0; k < how.count; ++k) {
                add(source, i, source.position, now);
            }
            continue; // `rate` counts the time that passed
        }
        if (how.rate <= 0.f || (!source.scene && now > source.began + how.seconds + 1e-6)) {
            continue;
        }
        const float since = source.owed[i];
        const float all = since + how.rate * nr::kTickSeconds;
        const auto due = static_cast<uint32_t>(all);
        for (uint32_t k = 1; k <= due; ++k) {
            // Along the way that the entity made, at the moment each was due.
            const float share = (static_cast<float>(k) - since) / (all - since);
            add(source, i, glm::mix(before, source.position, share),
                now - static_cast<double>((1.f - share) * nr::kTickSeconds));
        }
        source.owed[i] = all - std::floor(all);
    }
}

nr::Result<void> Effects::start(const nr::World& world, const std::string& path, nr::Entity entity) {
    if (path.empty() || !world.registry.valid(entity)) {
        return {};
    }
    const auto* transform = world.registry.try_get<nr::Transform>(entity);
    if (transform == nullptr) {
        return {};
    }
    const nr::Result<uint32_t> effect = find(path);
    if (!effect) {
        return std::unexpected(effect.error());
    }
    const auto* visual = world.registry.try_get<nr::Visual>(entity);
    Source source{.entity = entity,
                  .effect = *effect,
                  .position = transform->position,
                  .color = visual != nullptr ? to_linear(visual->color) : nr::Vec3(1.f),
                  .began = seconds_at(world.tick)};
    emit(source, source.position, true);
    if (std::ranges::any_of(effects_[*effect].emitters,
                            [](const auto& how) { return how.rate > 0.f && how.seconds > 0.f; })) {
        sources_.push_back(source);
    }
    return {};
}

nr::Result<void> Effects::update(const nr::World& world) {
    if (!book_) {
        if (nr::Result<void> loaded = load_book(); !loaded) {
            return loaded;
        }
    }
    if (tick_ == world.tick) {
        return {};
    }
    // The first look at a World shows what is there, and not what happened before anybody was watching.
    const bool watching = tick_.has_value();
    tick_ = world.tick;
    const double now = seconds_at(world.tick);
    // Still in the air at the tick before, from where the next frames start.
    std::erase_if(particles_, [&](const Particle& particle) {
        return particle.born + particle.life < now - nr::kTickSeconds;
    });
    full_ = full_ && particles_.size() >= kMaxParticles / 2;

    for (Source& source : sources_) {
        source.seen = false;
        if (source.scene) {
            continue;
        }
        const nr::Vec3 before = source.position;
        // It goes on where the entity was, if that is gone.
        if (const auto* transform = world.registry.valid(source.entity)
                                        ? world.registry.try_get<nr::Transform>(source.entity)
                                        : nullptr) {
            source.position = transform->position;
        }
        emit(source, before, false);
        source.seen = std::ranges::any_of(effects_[source.effect].emitters,
                                          [&](const nr::assets::ParticleEmitter& how) {
                                              return how.rate > 0.f && now < source.began + how.seconds;
                                          });
    }
    for (const auto [entity, emitter, transform] : world.registry.view<nr::Emitter, nr::Transform>().each()) {
        const nr::Result<uint32_t> effect = find(emitter.effect.path);
        if (!effect) {
            return std::unexpected(
                nr::Error(effect.error()).with(std::format("in entity '{}'", world.name_of(entity))));
        }
        auto source = std::ranges::find_if(sources_, [&](const Source& known) {
            return known.scene && known.entity == entity && known.effect == *effect;
        });
        const bool first = source == sources_.end();
        if (first) {
            source = sources_.insert(sources_.end(), {.entity = entity,
                                                      .effect = *effect,
                                                      .scene = true,
                                                      .position = transform.position,
                                                      .began = now});
        }
        source->seen = true;
        const auto* visual = world.registry.try_get<nr::Visual>(entity);
        source->color = visual != nullptr ? to_linear(visual->color) : nr::Vec3(1.f);
        const nr::Vec3 before = source->position;
        source->position = transform.position;
        emit(*source, before, first);
    }
    std::erase_if(sources_, [](const Source& source) { return !source.seen; });
    if (!watching) {
        return {};
    }

    struct Happened {
        const std::string& effect;
        nr::Entity entity;
    };

    const auto react = [&](const auto& events, const std::string& effect, auto member) -> nr::Result<void> {
        for (const auto& event : events) {
            if (nr::Result<void> started = start(world, effect, event.data.*member); !started) {
                return started;
            }
        }
        return {};
    };
    const EffectBook& book = *book_;
    const nr::Result<void> done =
        react(nr::events<PlayerJumped>(world), book.player_jumped, &PlayerJumped::player)
            .and_then([&] {
                return react(nr::events<PlayerPushed>(world), book.player_pushed, &PlayerPushed::player);
            })
            .and_then(
                [&] { return react(nr::events<PlayerFell>(world), book.player_fell, &PlayerFell::player); })
            .and_then(
                [&] { return react(nr::events<CrownTaken>(world), book.crown_taken, &CrownTaken::player); })
            .and_then([&] {
                return react(nr::events<CrownDropped>(world), book.crown_dropped, &CrownDropped::player);
            })
            .and_then([&] {
                return react(nr::events<PointScored>(world), book.point_scored, &PointScored::player);
            })
            .and_then([&] {
                return react(nr::events<ButtonPressed>(world), book.button_pressed, &ButtonPressed::button);
            });
    if (!done) {
        return done;
    }
    for (const nr::Event<MatchChanged>& event : nr::events<MatchChanged>(world)) {
        if (event.data.state == MatchState::Finished) {
            if (nr::Result<void> started = start(world, book.match_won, event.data.winner); !started) {
                return started;
            }
        }
    }
    return {};
}

void Effects::extract(float alpha, std::vector<nr::render::Particle>& out) const {
    out.clear();
    if (!tick_) {
        return;
    }
    const double now = seconds_at(*tick_) - static_cast<double>((1.f - alpha) * nr::kTickSeconds);
    for (const Particle& particle : particles_) {
        const auto age = static_cast<float>(now - particle.born);
        if (age < 0.f || age >= particle.life) {
            continue;
        }
        const nr::assets::ParticleEmitter& how = effects_[particle.effect].emitters[particle.emitter];
        const nr::Vec3 fall(0.f, -how.gravity, 0.f);
        nr::Vec3 position;
        nr::Vec3 velocity;
        if (how.drag > 1e-3f) {
            // The speed at which the air holds the fall, and what is left of the difference to it.
            const nr::Vec3 steady = fall / how.drag;
            const float left = std::exp(-how.drag * age);
            velocity = steady + (particle.velocity - steady) * left;
            position =
                particle.from + steady * age + (particle.velocity - steady) * ((1.f - left) / how.drag);
        } else {
            velocity = particle.velocity + fall * age;
            position = particle.from + (particle.velocity + fall * (0.5f * age)) * age;
        }
        const float share = age / particle.life;
        const float appear = how.fade_in > 0.f ? std::min(share / how.fade_in, 1.f) : 1.f;
        const float leave = how.fade_out > 0.f ? std::min((1.f - share) / how.fade_out, 1.f) : 1.f;
        out.push_back({.position = position,
                       .size = particle.size * glm::mix(1.f, how.grow, share),
                       .color = particle.color,
                       .opacity = how.opacity * appear * leave,
                       .stretch = velocity * how.stretch,
                       .glow = how.glow,
                       .angle = particle.angle + particle.spin * age,
                       .strength = how.strength,
                       .shape = how.shape,
                       .rank = particle.rank});
    }
}

} // namespace game
