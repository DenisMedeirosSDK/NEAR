#include "assets/quality.h"

#include "data/serialize.h"

namespace nr::assets {

Result<void> nr_validate(const Quality& quality) {
    if (quality.samples != 1 && quality.samples != 2 && quality.samples != 4 && quality.samples != 8) {
        return fail("samples is 1, 2, 4 or 8, got {}", quality.samples);
    }
    if (quality.sun_cascades > 4) {
        return fail("sun_cascades goes from 0 to 4, got {}", quality.sun_cascades);
    }
    if (quality.sun_shadow_size < 128 || quality.sun_shadow_size > 2048) {
        return fail("sun_shadow_size goes from 128 to 2048, got {}", quality.sun_shadow_size);
    }
    if (!(quality.sun_shadow_distance >= 1.f && quality.sun_shadow_distance <= 1000.f)) {
        return fail("sun_shadow_distance goes from 1 to 1000 meters, got {}", quality.sun_shadow_distance);
    }
    if (!(quality.particles >= 0.f && quality.particles <= 1.f)) {
        return fail("particles goes from 0 to 1, got {}", quality.particles);
    }
    return {};
}

Result<void> nr_validate(const QualityProfile& profile) {
    if (profile.version != 1) {
        return fail("version is {}; this build reads version 1", profile.version);
    }
    return {};
}

Result<QualityProfile> read_quality(std::string_view text, std::string_view source) {
    QualityProfile profile;
    if (Result<void> read = data::read_text(text, source, profile); !read) {
        return std::unexpected(std::move(read).error());
    }
    return profile;
}

Result<std::string> format_quality(std::string_view text, std::string_view source) {
    const Result<QualityProfile> profile = read_quality(text, source);
    if (!profile) {
        return std::unexpected(profile.error());
    }
    return json::write(data::write(*profile));
}

} // namespace nr::assets
