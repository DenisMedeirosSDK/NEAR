#include "assets/picture.h"

#include "core/file.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <format>
#include <memory>
#include <span>

#define STBI_NO_STDIO
#include <stb_image.h>
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

namespace nr::assets {

Result<void> write_png(const std::filesystem::path& path, const Picture& picture) {
    std::vector<std::byte> file;
    const auto append = [](void* context, void* data, int size) {
        const std::span bytes(static_cast<const std::byte*>(data), static_cast<size_t>(size));
        auto* out = static_cast<std::vector<std::byte>*>(context);
        out->insert(out->end(), bytes.begin(), bytes.end());
    };
    if (stbi_write_png_to_func(append, &file, static_cast<int>(picture.width),
                               static_cast<int>(picture.height), 4, picture.rgba.data(),
                               static_cast<int>(picture.width * 4)) == 0) {
        return fail("cannot encode {} as PNG ({}x{})", path_to_utf8(path), picture.width, picture.height);
    }
    return write_atomic(path, file);
}

Result<Picture> read_png(const std::filesystem::path& path) {
    const Result<std::vector<std::byte>> file = read_bytes(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    return decode_picture(*file, path_to_utf8(path));
}

Result<Picture> decode_picture(std::span<const std::byte> file, std::string_view name) {
    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size()),
                              &width, &height, &channels, 4),
        &stbi_image_free);
    if (!pixels) {
        return fail("{} is not a readable PNG or JPEG ({}); if it starts with 'version https://git-lfs', "
                    "run: git lfs "
                    "pull",
                    name, stbi_failure_reason());
    }
    Picture picture{
        .width = static_cast<uint32_t>(width), .height = static_cast<uint32_t>(height), .rgba = {}};
    const size_t bytes = static_cast<size_t>(picture.width) * picture.height * 4;
    picture.rgba.assign(pixels.get(), pixels.get() + bytes);
    return picture;
}

Comparison compare(const Picture& actual, const Picture& expected, Tolerance tolerance) {
    if (actual.width != expected.width || actual.height != expected.height) {
        return {.same = false,
                .report = std::format("size {}x{}, expected {}x{}", actual.width, actual.height,
                                      expected.width, expected.height),
                .difference = {}};
    }
    Comparison result{.same = true,
                      .report = {},
                      .difference = {.width = actual.width, .height = actual.height, .rgba = actual.rgba}};
    size_t different = 0;
    int largest = 0;
    std::string first;
    for (uint32_t y = 0; y < actual.height; ++y) {
        for (uint32_t x = 0; x < actual.width; ++x) {
            const std::array<uint8_t, 4> a = actual.at(x, y);
            const std::array<uint8_t, 4> b = expected.at(x, y);
            int pixel = 0;
            for (size_t c = 0; c < 4; ++c) {
                pixel = std::max(pixel, std::abs(int{a[c]} - int{b[c]}));
            }
            largest = std::max(largest, pixel);
            uint8_t* out = &result.difference.rgba[(static_cast<size_t>(y) * actual.width + x) * 4];
            if (pixel <= tolerance.channel) {
                std::ranges::transform(std::span(out, 3), out,
                                       [](uint8_t v) { return static_cast<uint8_t>(v / 4); });
                continue;
            }
            constexpr std::array<uint8_t, 4> kRed{255, 0, 0, 255};
            std::memcpy(out, kRed.data(), kRed.size());
            if (++different == 1) {
                first = std::format("first at ({}, {}): got ({}, {}, {}, {}), expected ({}, {}, {}, {})", x,
                                    y, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
            }
        }
    }
    const double fraction =
        static_cast<double>(different) / std::max(1.0, static_cast<double>(actual.rgba.size()) / 4.0);
    result.same = fraction <= tolerance.fraction;
    if (different > 0) {
        result.report = std::format("{} pixels ({:.2f}%) differ by more than {}, at most by {}; {}",
                                    different, fraction * 100.0, tolerance.channel, largest, first);
    }
    return result;
}

} // namespace nr::assets
