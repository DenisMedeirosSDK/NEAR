#include "assets/cooked.h"

#include "core/file.h"
#include "core/hash.h"
#include "data/binary.h"

#include <algorithm>
#include <fstream>
#include <type_traits>
#include <utility>

namespace nr::assets {
namespace {

constexpr uint32_t kMagic = 0x4b43524e; // "NRCK"

template <class T>
void write_array(data::BinaryWriter& out, const std::vector<T>& items) {
    static_assert(std::is_trivially_copyable_v<T>);
    out.pod(static_cast<uint64_t>(items.size()));
    out.raw(items.data(), items.size() * sizeof(T));
}

template <class T>
std::vector<T> read_array(data::BinaryReader& in) {
    static_assert(std::is_trivially_copyable_v<T>);
    const auto count = in.pod<uint64_t>();
    if (count > in.remaining() / sizeof(T)) {
        in.fail();
        return {};
    }
    std::vector<T> items(static_cast<size_t>(count));
    in.raw(items.data(), items.size() * sizeof(T));
    return items;
}

// How many items follow; each takes at least a byte, so a larger count is damage.
uint32_t read_count(data::BinaryReader& in) {
    const auto count = in.pod<uint32_t>();
    if (count > in.remaining()) {
        in.fail();
        return 0;
    }
    return count;
}

enum class Content : uint32_t { Model, Texture, Sound };

std::string_view name_of(Content kind) {
    switch (kind) {
    case Content::Model:
        return "model";
    case Content::Texture:
        return "texture";
    case Content::Sound:
        return "sound";
    }
    return "file of an unknown kind";
}

struct Opened {
    CookedSource source;
    Content kind = Content::Model;
    std::span<const std::byte> content;
};

Result<Opened> open(std::span<const std::byte> file) {
    data::BinaryReader in(file);
    if (in.pod<uint32_t>() != kMagic) {
        return fail("it is not a cooked file");
    }
    if (const auto format = in.pod<uint32_t>(); format != kCookedFormat) {
        return fail("it has format {}, and this build reads {}", format, kCookedFormat);
    }
    const auto hash = in.pod<uint64_t>();
    const size_t start = in.position();
    if (in.failed() || hash_bytes(file.subspan(start)) != hash) {
        return fail("it is damaged");
    }
    Opened opened;
    opened.source.key = in.pod<uint64_t>();
    const uint32_t files = read_count(in);
    opened.source.files.reserve(files);
    for (uint32_t i = 0; i < files; ++i) {
        opened.source.files.push_back(in.string());
    }
    opened.kind = in.pod<Content>();
    if (in.failed()) {
        return fail("it is damaged");
    }
    opened.content = file.subspan(in.position());
    return opened;
}

Result<data::BinaryReader> open_as(std::span<const std::byte> file, Content kind) {
    const Result<Opened> opened = open(file);
    if (!opened) {
        return std::unexpected(opened.error());
    }
    if (opened->kind != kind) {
        return fail("it is a {}", name_of(opened->kind));
    }
    return data::BinaryReader(opened->content);
}

Result<void> check_end(const data::BinaryReader& in) {
    if (in.failed() || in.remaining() != 0) {
        return fail("its content does not match its format; was kCookedFormat changed with it?");
    }
    return {};
}

data::BinaryWriter start(const CookedSource& source, Content kind) {
    data::BinaryWriter body;
    body.pod(source.key);
    body.pod(static_cast<uint32_t>(source.files.size()));
    for (const std::string& file : source.files) {
        body.string(file);
    }
    body.pod(kind);
    return body;
}

std::vector<std::byte> finish(const data::BinaryWriter& body) {
    data::BinaryWriter out;
    out.pod(kMagic);
    out.pod(kCookedFormat);
    out.pod(hash_bytes(body.bytes));
    out.raw(body.bytes.data(), body.bytes.size());
    return std::move(out.bytes);
}

void write_texture(data::BinaryWriter& body, const Texture& texture) {
    body.pod(texture.width);
    body.pod(texture.height);
    body.pod(texture.mips);
    body.pod(texture.format);
    write_array(body, texture.bytes);
}

Texture read_texture(data::BinaryReader& in) {
    Texture texture;
    texture.width = in.pod<uint32_t>();
    texture.height = in.pod<uint32_t>();
    texture.mips = in.pod<uint32_t>();
    texture.format = in.pod<TextureFormat>();
    texture.bytes = read_array<std::byte>(in);
    return texture;
}

static_assert(std::is_trivially_copyable_v<JointPose> && sizeof(JointPose) == 40);

template <class T>
void write_track(data::BinaryWriter& body, const Track<T>& track) {
    body.pod(track.steps);
    write_array(body, track.times);
    write_array(body, track.values);
}

template <class T>
void read_track(data::BinaryReader& in, Track<T>& track) {
    track.steps = in.pod<bool>();
    track.times = read_array<float>(in);
    track.values = read_array<T>(in);
    if (track.times.size() != track.values.size()) {
        in.fail();
    }
}

// Says which asset it was and how to make it again.
template <class T>
Result<T> load(const std::filesystem::path& folder, std::string_view asset,
               Result<T> (*read)(std::span<const std::byte>)) {
    const std::filesystem::path path = cooked_path(folder, asset);
    const Result<std::vector<std::byte>> file = read_bytes(path);
    Result<T> content = file ? read(*file) : Result<T>(std::unexpected(file.error()));
    if (!content) {
        return forward_error(std::move(content), "loading asset '{}' from {}; run: python tools/near.py cook",
                             asset, path_to_utf8(path));
    }
    return content;
}

} // namespace

std::filesystem::path cooked_path(const std::filesystem::path& folder, std::string_view asset) {
    std::filesystem::path path = folder / path_from_utf8(asset);
    path += ".cooked";
    return path;
}

std::vector<std::byte> write_cooked(const Model& model, const CookedSource& source) {
    data::BinaryWriter body = start(source, Content::Model);
    body.pod(static_cast<uint32_t>(model.parts.size()));
    for (const ModelPart& part : model.parts) {
        body.pod(part.material);
        write_array(body, part.mesh.vertices);
        write_array(body, part.mesh.indices);
        write_array(body, part.mesh.lods);
        write_array(body, part.mesh.skin);
        body.raw(&part.mesh.cube, sizeof(part.mesh.cube));
        body.raw(&part.mesh.uv_low, sizeof(part.mesh.uv_low));
        body.raw(&part.mesh.uv_high, sizeof(part.mesh.uv_high));
        body.raw(&part.mesh.bounds, sizeof(part.mesh.bounds));
    }
    body.pod(static_cast<uint32_t>(model.materials.size()));
    for (const ModelMaterial& material : model.materials) {
        body.string(material.name);
        data::save(body, material.base_color);
        body.pod(material.metallic);
        body.pod(material.roughness);
        data::save(body, material.emission);
        body.pod(material.color_texture);
        body.pod(material.surface_texture);
        body.pod(material.normal_texture);
        body.pod(material.emission_texture);
    }
    body.pod(static_cast<uint32_t>(model.textures.size()));
    for (const Texture& texture : model.textures) {
        write_texture(body, texture);
    }
    body.pod(static_cast<uint32_t>(model.skeleton.joints.size()));
    for (const Joint& joint : model.skeleton.joints) {
        body.string(joint.name);
        body.pod(joint.parent);
        body.raw(&joint.rest, sizeof(joint.rest));
        body.raw(&joint.inverse_bind, sizeof(joint.inverse_bind));
    }
    body.pod(static_cast<uint32_t>(model.clips.size()));
    for (const Clip& clip : model.clips) {
        body.string(clip.name);
        body.pod(clip.seconds);
        for (const JointTracks& tracks : clip.joints) {
            write_track(body, tracks.translation);
            write_track(body, tracks.rotation);
            write_track(body, tracks.scale);
        }
    }
    return finish(body);
}

std::vector<std::byte> write_cooked(const Texture& texture, const CookedSource& source) {
    data::BinaryWriter body = start(source, Content::Texture);
    write_texture(body, texture);
    return finish(body);
}

std::vector<std::byte> write_cooked(const Sound& sound, const CookedSource& source) {
    data::BinaryWriter body = start(source, Content::Sound);
    body.pod(sound.channels);
    write_array(body, sound.samples);
    return finish(body);
}

Result<CookedSource> cooked_source(std::span<const std::byte> file) {
    Result<Opened> opened = open(file);
    if (!opened) {
        return std::unexpected(std::move(opened).error());
    }
    return std::move(opened->source);
}

Result<Model> read_cooked_model(std::span<const std::byte> file) {
    Result<data::BinaryReader> opened = open_as(file, Content::Model);
    if (!opened) {
        return std::unexpected(std::move(opened).error());
    }
    data::BinaryReader& in = *opened;
    Model model;
    model.parts.resize(read_count(in));
    for (ModelPart& part : model.parts) {
        part.material = in.pod<uint32_t>();
        part.mesh.vertices = read_array<PackedVertex>(in);
        part.mesh.indices = read_array<uint32_t>(in);
        part.mesh.lods = read_array<Lod>(in);
        part.mesh.skin = read_array<VertexSkin>(in);
        in.raw(&part.mesh.cube, sizeof(part.mesh.cube));
        in.raw(&part.mesh.uv_low, sizeof(part.mesh.uv_low));
        in.raw(&part.mesh.uv_high, sizeof(part.mesh.uv_high));
        in.raw(&part.mesh.bounds, sizeof(part.mesh.bounds));
    }
    model.materials.resize(read_count(in));
    for (ModelMaterial& material : model.materials) {
        material.name = in.string();
        data::load(in, material.base_color);
        material.metallic = in.pod<float>();
        material.roughness = in.pod<float>();
        data::load(in, material.emission);
        material.color_texture = in.pod<uint32_t>();
        material.surface_texture = in.pod<uint32_t>();
        material.normal_texture = in.pod<uint32_t>();
        material.emission_texture = in.pod<uint32_t>();
    }
    model.textures.resize(read_count(in));
    for (Texture& texture : model.textures) {
        texture = read_texture(in);
    }
    model.skeleton.joints.resize(read_count(in));
    for (Joint& joint : model.skeleton.joints) {
        joint.name = in.string();
        joint.parent = in.pod<uint32_t>();
        in.raw(&joint.rest, sizeof(joint.rest));
        in.raw(&joint.inverse_bind, sizeof(joint.inverse_bind));
    }
    model.clips.resize(read_count(in));
    for (Clip& clip : model.clips) {
        clip.name = in.string();
        clip.seconds = in.pod<float>();
        clip.joints.resize(model.skeleton.joints.size());
        for (JointTracks& tracks : clip.joints) {
            read_track(in, tracks.translation);
            read_track(in, tracks.rotation);
            read_track(in, tracks.scale);
        }
    }
    if (Result<void> ended = check_end(in); !ended) {
        return std::unexpected(std::move(ended).error());
    }
    return model;
}

Result<Texture> read_cooked_texture(std::span<const std::byte> file) {
    Result<data::BinaryReader> opened = open_as(file, Content::Texture);
    if (!opened) {
        return std::unexpected(std::move(opened).error());
    }
    Texture texture = read_texture(*opened);
    if (Result<void> ended = check_end(*opened); !ended) {
        return std::unexpected(std::move(ended).error());
    }
    return texture;
}

Result<Sound> read_cooked_sound(std::span<const std::byte> file) {
    Result<data::BinaryReader> opened = open_as(file, Content::Sound);
    if (!opened) {
        return std::unexpected(std::move(opened).error());
    }
    Sound sound;
    sound.channels = opened->pod<uint32_t>();
    sound.samples = read_array<int16_t>(*opened);
    if (Result<void> ended = check_end(*opened); !ended) {
        return std::unexpected(std::move(ended).error());
    }
    if (sound.channels < 1 || sound.channels > 2 || sound.samples.size() % sound.channels != 0) {
        return fail("it has {} channels and {} samples", sound.channels, sound.samples.size());
    }
    return sound;
}

Result<Model> load_model(const std::filesystem::path& folder, std::string_view asset) {
    return load<Model>(folder, asset, read_cooked_model);
}

Result<Texture> load_texture(const std::filesystem::path& folder, std::string_view asset) {
    return load<Texture>(folder, asset, read_cooked_texture);
}

Result<Sound> load_sound(const std::filesystem::path& folder, std::string_view asset) {
    return load<Sound>(folder, asset, read_cooked_sound);
}

Result<SoundFile> SoundFile::open(const std::filesystem::path& folder, std::string_view asset) {
    SoundFile sound;
    sound.path_ = cooked_path(folder, asset);
    const auto damaged = [&](std::string_view what) {
        return fail("loading asset '{}' from {}: {}; run: python tools/near.py cook", asset,
                    path_to_utf8(sound.path_), what);
    };
    std::ifstream file(sound.path_, std::ios::binary | std::ios::ate);
    if (!file) {
        return damaged("it cannot be opened");
    }
    const auto size = static_cast<uint64_t>(file.tellg());
    // More than what comes before the samples, whose hash is not checked: it would mean reading them all.
    std::vector<std::byte> bytes(static_cast<size_t>(std::min<uint64_t>(size, 4096)));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    data::BinaryReader in(bytes);
    if (in.pod<uint32_t>() != kMagic || in.pod<uint32_t>() != kCookedFormat) {
        return damaged("it is not a cooked file of this build");
    }
    in.pod<uint64_t>(); // hash
    in.pod<uint64_t>(); // key
    const uint32_t files = read_count(in);
    for (uint32_t i = 0; i < files; ++i) {
        in.string();
    }
    const auto kind = in.pod<Content>();
    sound.channels_ = in.pod<uint32_t>();
    const auto samples = in.pod<uint64_t>();
    sound.start_ = in.position();
    if (!file || in.failed() || kind != Content::Sound) {
        return damaged("it is not a sound");
    }
    if (sound.channels_ < 1 || sound.channels_ > 2 || samples == 0 || samples % sound.channels_ != 0 ||
        size - sound.start_ != samples * sizeof(int16_t)) {
        return damaged("it is damaged");
    }
    sound.frames_ = samples / sound.channels_;
    return sound;
}

Result<void> SoundFile::read(uint64_t frame, std::span<int16_t> out) const {
    std::ifstream file(path_, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(start_ + frame * channels_ * sizeof(int16_t)));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size_bytes()));
    if (!file) {
        return fail("cannot read {} samples of {} from frame {}", out.size(), path_to_utf8(path_), frame);
    }
    return {};
}

} // namespace nr::assets
