#include "assets/cooked.h"

#include "core/file.h"
#include "core/hash.h"
#include "data/binary.h"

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

struct Opened {
    CookedSource source;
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
    if (in.failed()) {
        return fail("it is damaged");
    }
    opened.content = file.subspan(in.position());
    return opened;
}

} // namespace

std::filesystem::path cooked_path(const std::filesystem::path& folder, std::string_view asset) {
    std::filesystem::path path = folder / path_from_utf8(asset);
    path += ".cooked";
    return path;
}

std::vector<std::byte> write_cooked(const Model& model, const CookedSource& source) {
    data::BinaryWriter body;
    body.pod(source.key);
    body.pod(static_cast<uint32_t>(source.files.size()));
    for (const std::string& file : source.files) {
        body.string(file);
    }
    body.pod(static_cast<uint32_t>(model.parts.size()));
    for (const ModelPart& part : model.parts) {
        body.pod(part.material);
        write_array(body, part.mesh.vertices);
        write_array(body, part.mesh.indices);
        write_array(body, part.mesh.lods);
        body.raw(&part.mesh.cube, sizeof(part.mesh.cube));
        body.raw(&part.mesh.uv_low, sizeof(part.mesh.uv_low));
        body.raw(&part.mesh.uv_high, sizeof(part.mesh.uv_high));
        body.raw(&part.mesh.bounds, sizeof(part.mesh.bounds));
    }
    body.pod(static_cast<uint32_t>(model.materials.size()));
    for (const ModelMaterial& material : model.materials) {
        body.string(material.name);
        data::save(body, material.base_color);
        body.pod(material.texture);
    }
    body.pod(static_cast<uint32_t>(model.textures.size()));
    for (const Texture& texture : model.textures) {
        body.pod(texture.width);
        body.pod(texture.height);
        body.pod(texture.mips);
        body.pod(texture.format);
        write_array(body, texture.bytes);
    }

    data::BinaryWriter out;
    out.pod(kMagic);
    out.pod(kCookedFormat);
    out.pod(hash_bytes(body.bytes));
    out.raw(body.bytes.data(), body.bytes.size());
    return std::move(out.bytes);
}

Result<CookedSource> cooked_source(std::span<const std::byte> file) {
    Result<Opened> opened = open(file);
    if (!opened) {
        return std::unexpected(std::move(opened).error());
    }
    return std::move(opened->source);
}

Result<Model> read_cooked_model(std::span<const std::byte> file) {
    const Result<Opened> opened = open(file);
    if (!opened) {
        return std::unexpected(opened.error());
    }
    data::BinaryReader in(opened->content);
    Model model;
    model.parts.resize(read_count(in));
    for (ModelPart& part : model.parts) {
        part.material = in.pod<uint32_t>();
        part.mesh.vertices = read_array<PackedVertex>(in);
        part.mesh.indices = read_array<uint32_t>(in);
        part.mesh.lods = read_array<Lod>(in);
        in.raw(&part.mesh.cube, sizeof(part.mesh.cube));
        in.raw(&part.mesh.uv_low, sizeof(part.mesh.uv_low));
        in.raw(&part.mesh.uv_high, sizeof(part.mesh.uv_high));
        in.raw(&part.mesh.bounds, sizeof(part.mesh.bounds));
    }
    model.materials.resize(read_count(in));
    for (ModelMaterial& material : model.materials) {
        material.name = in.string();
        data::load(in, material.base_color);
        material.texture = in.pod<uint32_t>();
    }
    model.textures.resize(read_count(in));
    for (Texture& texture : model.textures) {
        texture.width = in.pod<uint32_t>();
        texture.height = in.pod<uint32_t>();
        texture.mips = in.pod<uint32_t>();
        texture.format = in.pod<TextureFormat>();
        texture.bytes = read_array<std::byte>(in);
    }
    if (in.failed() || in.remaining() != 0) {
        return fail("its content does not match its format; was kCookedFormat changed with it?");
    }
    return model;
}

Result<Model> load_model(const std::filesystem::path& folder, std::string_view asset) {
    const std::filesystem::path path = cooked_path(folder, asset);
    const Result<std::vector<std::byte>> file = read_bytes(path);
    Result<Model> model = file ? read_cooked_model(*file) : Result<Model>(std::unexpected(file.error()));
    if (!model) {
        return forward_error(std::move(model), "loading asset '{}' from {}; run: python tools/near.py cook",
                             asset, path_to_utf8(path));
    }
    return model;
}

} // namespace nr::assets
