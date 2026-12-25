#include "cook/cook.h"

#include "assets/cooked.h"
#include "cook/gltf.h"
#include "cook/mesh.h"
#include "cook/sound.h"
#include "cook/texture.h"
#include "core/file.h"
#include "core/hash.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

namespace nr::cook {
namespace {

// Change it when the same source has to give another result. tests/cook/cook_test.cpp notices when it was
// forgotten.
constexpr uint32_t kCookVersion = 4;

bool is_model(const std::filesystem::path& path) {
    return path.extension() == ".glb" || path.extension() == ".gltf";
}

bool is_picture(const std::filesystem::path& path) {
    return path.extension() == ".png" || path.extension() == ".jpg" || path.extension() == ".jpeg";
}

bool is_sound(const std::filesystem::path& path) {
    return path.extension() == ".wav";
}

// Hash of everything the cooked file depends on.
Result<uint64_t> key_of(const std::filesystem::path& source, const std::vector<std::string>& files) {
    const std::array versions{kCookVersion, assets::kCookedFormat};
    uint64_t key = hash_bytes(std::as_bytes(std::span(versions)));
    std::vector<std::filesystem::path> paths{source};
    for (const std::string& file : files) {
        key = hash_string(file, key);
        paths.push_back(source.parent_path() / path_from_utf8(file));
    }
    for (const std::filesystem::path& path : paths) {
        const Result<std::vector<std::byte>> bytes = read_bytes(path);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        key = hash_bytes(*bytes, key);
    }
    return key;
}

bool is_current(const std::filesystem::path& source, const std::filesystem::path& target) {
    const Result<std::vector<std::byte>> file = read_bytes(target);
    if (!file) {
        return false;
    }
    const Result<assets::CookedSource> made_from = assets::cooked_source(*file);
    if (!made_from) {
        return false;
    }
    const Result<uint64_t> key = key_of(source, made_from->files);
    return key && *key == made_from->key;
}

// Around the model in every clip, so that nothing it reaches is left out of the picture or of a shadow. Clips
// are looked at from time to time and mixed when played, so with some room. One for all the parts: where they
// meet, their moved vertices are rounded in the same way.
assets::Sphere moving_bounds(const ImportedModel& model) {
    constexpr float kStep = 1.f / 15.f;
    constexpr float kRoom = 1.1f;
    const size_t joints = model.skeleton.joints.size();
    std::vector<assets::JointPose> pose(joints);
    std::vector<Mat4> places(joints);
    std::vector<Mat4> skin(joints);
    Vec3 low(std::numeric_limits<float>::max());
    Vec3 high(std::numeric_limits<float>::lowest());
    const auto look = [&] {
        for (const ImportedPart& part : model.parts) {
            for (size_t i = 0; i < part.mesh.vertices.size(); ++i) {
                const Vec3 at = assets::skinned(part.mesh.vertices[i].position, part.mesh.skin[i], skin);
                low = glm::min(low, at);
                high = glm::max(high, at);
            }
        }
    };
    std::ranges::fill(skin, Mat4(1.f)); // as it was made
    look();
    for (const assets::Clip& clip : model.clips) {
        const auto steps = static_cast<int>(std::ceil(clip.seconds / kStep));
        for (int step = 0; step <= steps; ++step) {
            assets::sample(model.skeleton, clip, static_cast<float>(step) * kStep, pose);
            assets::to_model(model.skeleton, pose, places);
            assets::to_skin(model.skeleton, places, skin);
            look();
        }
    }
    return {.center = (low + high) * 0.5f, .radius = glm::distance(low, high) * 0.5f * kRoom};
}

assets::Model cook_model(const ImportedModel& imported) {
    assets::Model model{.parts = {}, .materials = imported.materials, .textures = {}};
    assets::Cube cube = assets::cube_around(imported.parts.front().mesh);
    for (const ImportedPart& part : imported.parts) {
        cube = assets::cube_around(cube, assets::cube_around(part.mesh));
    }
    model.parts.reserve(imported.parts.size());
    for (const ImportedPart& part : imported.parts) {
        model.parts.push_back({.mesh = make_mesh(part.mesh, cube), .material = part.material});
    }
    if (!imported.skeleton.joints.empty()) {
        const assets::Sphere bounds = moving_bounds(imported);
        for (assets::ModelPart& part : model.parts) {
            part.mesh.bounds = bounds;
        }
    }
    model.skeleton = imported.skeleton;
    model.clips = imported.clips;
    model.textures.reserve(imported.pictures.size());
    for (const ImportedPicture& imported_picture : imported.pictures) {
        model.textures.push_back(make_texture(imported_picture.picture, imported_picture.format));
    }
    return model;
}

Result<std::vector<std::byte>> cooked_model(const std::filesystem::path& source,
                                            const assets::CookedSource& made_from) {
    const Result<ImportedModel> imported = read_gltf(source);
    if (!imported) {
        return std::unexpected(imported.error());
    }
    return assets::write_cooked(cook_model(*imported), made_from);
}

Result<std::vector<std::byte>> cooked_texture(const std::filesystem::path& source,
                                              const assets::CookedSource& made_from) {
    const std::string name = path_to_utf8(source);
    const Result<std::vector<std::byte>> file = read_bytes(source);
    if (!file) {
        return std::unexpected(file.error());
    }
    const Result<assets::Picture> picture = assets::decode_picture(*file, name);
    if (!picture) {
        return std::unexpected(picture.error());
    }
    return assets::write_cooked(make_texture(*picture, assets::texture_format(name)), made_from);
}

Result<std::vector<std::byte>> cooked_sound(const std::filesystem::path& source,
                                            const assets::CookedSource& made_from) {
    const Result<std::vector<std::byte>> file = read_bytes(source);
    if (!file) {
        return std::unexpected(file.error());
    }
    Result<assets::Sound> sound = read_sound(*file);
    if (!sound) {
        return forward_error(std::move(sound), "cooking {}", path_to_utf8(source));
    }
    return assets::write_cooked(*sound, made_from);
}

Result<void> cook_file(const std::filesystem::path& source, const std::filesystem::path& target) {
    Result<std::vector<std::string>> files =
        is_model(source) ? gltf_files(source) : Result<std::vector<std::string>>();
    if (!files) {
        return std::unexpected(std::move(files).error());
    }
    // Before reading the asset: if a file changes meanwhile, the key is the old one and it is cooked again.
    Result<uint64_t> key = key_of(source, *files);
    if (!key) {
        return forward_error(std::move(key), "used by {}", path_to_utf8(source));
    }
    const assets::CookedSource made_from{.key = *key, .files = std::move(*files)};
    const Result<std::vector<std::byte>> content = is_model(source)   ? cooked_model(source, made_from)
                                                   : is_sound(source) ? cooked_sound(source, made_from)
                                                                      : cooked_texture(source, made_from);
    if (!content) {
        return std::unexpected(content.error());
    }
    Result<void> written = write_atomic(target, *content);
    // On Windows a file cannot be replaced while another process reads it, such as a second cook that has
    // just written the same.
    if (!written && is_current(source, target)) {
        return {};
    }
    return written;
}

} // namespace

Result<Report> cook(const std::filesystem::path& assets, const std::filesystem::path& output, bool force) {
    std::vector<std::filesystem::path> sources;
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(assets, error), end; !error && it != end;
         it.increment(error)) {
        if (it->is_directory() && path_to_utf8(it->path().filename()).starts_with('_')) {
            it.disable_recursion_pending();
        } else if (it->is_regular_file() &&
                   (is_model(it->path()) || is_picture(it->path()) || is_sound(it->path()))) {
            sources.push_back(it->path());
        }
    }
    if (error) {
        return fail("cannot list the assets in {}: {}", path_to_utf8(assets), error.message());
    }
    std::ranges::sort(sources);

    Report report;
    std::vector<std::filesystem::path> targets;
    targets.reserve(sources.size());
    for (const std::filesystem::path& source : sources) {
        const std::string name = path_to_utf8(source.lexically_relative(assets));
        const std::filesystem::path& target = targets.emplace_back(assets::cooked_path(output, name));
        if (!force && is_current(source, target)) {
            ++report.current;
        } else if (Result<void> cooked = cook_file(source, target); cooked) {
            report.cooked.push_back(name);
        } else {
            report.errors.push_back(std::move(cooked).error());
        }
    }

    // What is left of assets that were deleted or renamed. Listed first: the folder changes while deleting.
    std::vector<std::filesystem::path> old;
    if (std::filesystem::is_directory(output, error)) {
        for (std::filesystem::recursive_directory_iterator it(output, error), end; !error && it != end;
             it.increment(error)) {
            if (it->path().extension() == ".cooked" &&
                std::ranges::find(targets, it->path()) == targets.end()) {
                old.push_back(it->path());
            }
        }
    }
    std::ranges::sort(old);
    for (const std::filesystem::path& path : old) {
        if (std::filesystem::remove(path, error)) {
            report.removed.push_back(path_to_utf8(path.lexically_relative(output).replace_extension()));
        }
    }
    return report;
}

} // namespace nr::cook
