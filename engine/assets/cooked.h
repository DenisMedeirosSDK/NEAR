#pragma once

// Assets as the game reads them: made from the files in assets/ by engine/cook, ready to copy, and valid only
// for the build that made them. `near cook` writes them to .near/cooked/, under the name of their source.

#include "assets/model.h"
#include "assets/sound.h"
#include "assets/texture.h"
#include "core/error.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nr::assets {

// Change it with the layout of anything written below, or of what it contains. It is part of
// CookedSource::key, so everything is cooked again.
inline constexpr uint32_t kCookedFormat = 6;

// What a cooked file was made from.
struct CookedSource {
    uint64_t key = 0;               // hash of the sources and of the way they are cooked
    std::vector<std::string> files; // besides the asset itself, relative to its folder

    bool operator==(const CookedSource&) const = default;
};

// "models/crate.glb" in .near/cooked -> .near/cooked/models/crate.glb.cooked
std::filesystem::path cooked_path(const std::filesystem::path& folder, std::string_view asset);

std::vector<std::byte> write_cooked(const Model& model, const CookedSource& source);
std::vector<std::byte> write_cooked(const Texture& texture, const CookedSource& source);
std::vector<std::byte> write_cooked(const Sound& sound, const CookedSource& source);

// Fails when the file is damaged or from another version of the engine.
Result<CookedSource> cooked_source(std::span<const std::byte> file);
Result<Model> read_cooked_model(std::span<const std::byte> file);
Result<Texture> read_cooked_texture(std::span<const std::byte> file);
Result<Sound> read_cooked_sound(std::span<const std::byte> file);

// The asset by its logical path. The error says how to cook it.
Result<Model> load_model(const std::filesystem::path& folder, std::string_view asset);
Result<Texture> load_texture(const std::filesystem::path& folder, std::string_view asset);
Result<Sound> load_sound(const std::filesystem::path& folder, std::string_view asset);

// A cooked sound read a part at a time, for music, which is too long to keep in memory. The file is open only
// while it is read, so that near cook can replace it with the game open.
class SoundFile {
public:
    static Result<SoundFile> open(const std::filesystem::path& folder, std::string_view asset);

    uint32_t channels() const { return channels_; }

    uint64_t frames() const { return frames_; }

    // The samples from `frame` on, which must exist, as many as fit in `out` whole.
    Result<void> read(uint64_t frame, std::span<int16_t> out) const;

private:
    std::filesystem::path path_;
    uint64_t start_ = 0; // of the samples, in bytes
    uint32_t channels_ = 1;
    uint64_t frames_ = 0;
};

} // namespace nr::assets
