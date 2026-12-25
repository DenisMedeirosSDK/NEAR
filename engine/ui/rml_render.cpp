#include "ui/rml_render.h"

#include "assets/cooked.h"
#include "assets/picture.h"
#include "core/assert.h"
#include "render/renderer.h"

#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/Matrix4.h>
#include <RmlUi/Core/Vertex.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <type_traits>
#include <utility>

namespace nr::ui {

namespace {

struct Geometry {
    std::vector<render::UiVertex> vertices;
    std::vector<uint32_t> indices;
};

Geometry& geometry_at(Rml::CompiledGeometryHandle handle) {
    return *reinterpret_cast<Geometry*>(handle); // NOLINT(performance-no-int-to-ptr): RmlUi's handles
}

// RmlUi multiplies colors by alpha before they are light; the renderer does it after.
std::array<uint8_t, 4> straight(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha) {
    if (alpha == 0) {
        return {255, 255, 255, 0}; // so that the edge of a letter does not darken
    }
    const auto channel = [&](uint8_t value) {
        return static_cast<uint8_t>(std::min(255, (int{value} * 255 + alpha / 2) / alpha));
    };
    return {channel(red), channel(green), channel(blue), alpha};
}

// 0 is RmlUi's failure, and a texture that nobody will draw needs a handle too.
constexpr Rml::TextureHandle kNoTexture = ~Rml::TextureHandle{0};

} // namespace

RmlRender::~RmlRender() {
    release_textures();
}

void RmlRender::begin(render::UiLayer& out, int32_t x, int32_t y, const render::UiClip& clip) {
    out_ = &out;
    origin_ = {static_cast<float>(x), static_cast<float>(y)};
    bounds_ = clip;
    scissor_.reset();
    transform_.reset();
}

void RmlRender::release_textures() {
    for (const render::TextureId texture : released_) {
        renderer_->remove_texture(texture);
    }
    released_.clear();
}

Rml::CompiledGeometryHandle RmlRender::CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                       Rml::Span<const int> indices) {
    auto geometry = std::make_unique<Geometry>();
    geometry->vertices.reserve(vertices.size());
    for (const Rml::Vertex& vertex : vertices) {
        const auto [red, green, blue, alpha] =
            straight(vertex.colour.red, vertex.colour.green, vertex.colour.blue, vertex.colour.alpha);
        geometry->vertices.push_back({.position = {vertex.position.x, vertex.position.y},
                                      .uv = {vertex.tex_coord.x, vertex.tex_coord.y},
                                      .color = uint32_t{red} | uint32_t{green} << 8U | uint32_t{blue} << 16U |
                                               uint32_t{alpha} << 24U});
    }
    geometry->indices.reserve(indices.size());
    for (const int index : indices) {
        geometry->indices.push_back(static_cast<uint32_t>(index));
    }
    ++geometries_;
    return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry.release());
}

void RmlRender::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
    const std::unique_ptr<Geometry> gone(&geometry_at(geometry));
}

render::UiClip RmlRender::clip() const {
    if (!scissor_) {
        return bounds_;
    }
    return {.left = std::max(bounds_.left, scissor_->left),
            .top = std::max(bounds_.top, scissor_->top),
            .right = std::min(bounds_.right, scissor_->right),
            .bottom = std::min(bounds_.bottom, scissor_->bottom)};
}

void RmlRender::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation,
                               Rml::TextureHandle texture) {
    NR_ASSERT(out_ != nullptr, "RmlUi draws only inside Document::draw");
    const Geometry& geometry = geometry_at(handle);
    const render::UiClip cut = clip();
    if (cut.right <= cut.left || cut.bottom <= cut.top || geometry.indices.empty()) {
        return;
    }
    const auto first_vertex = static_cast<uint32_t>(out_->vertices.size());
    const auto first_index = static_cast<uint32_t>(out_->indices.size());
    for (render::UiVertex vertex : geometry.vertices) {
        vertex.position += Vec2(translation.x, translation.y);
        if (transform_) {
            const Vec4 moved = *transform_ * Vec4(vertex.position, 0.f, 1.f);
            vertex.position = Vec2(moved) / moved.w;
        }
        vertex.position += origin_;
        out_->vertices.push_back(vertex);
    }
    for (const uint32_t index : geometry.indices) {
        out_->indices.push_back(first_vertex + index);
    }
    const render::TextureId id{texture == kNoTexture ? 0 : static_cast<uint32_t>(texture)};
    const auto index_count = static_cast<uint32_t>(geometry.indices.size());
    if (!out_->draws.empty()) {
        render::UiDraw& last = out_->draws.back();
        if (last.clip == cut && last.texture == id && last.first_index + last.index_count == first_index) {
            last.index_count += index_count;
            return;
        }
    }
    out_->draws.push_back(
        {.clip = cut, .first_index = first_index, .index_count = index_count, .texture = id});
}

Rml::TextureHandle RmlRender::LoadTexture(Rml::Vector2i& size, const Rml::String& source) {
    const Result<assets::Texture> texture = assets::load_texture(cooked_, source);
    if (!texture) {
        Rml::Log::Message(Rml::Log::LT_ERROR, "%s", texture.error().to_string().c_str());
        return 0;
    }
    size = {static_cast<int>(texture->width), static_cast<int>(texture->height)};
    if (renderer_ == nullptr) {
        return kNoTexture;
    }
    const Result<render::TextureId> id = renderer_->add_texture(source, *texture);
    if (!id) {
        Rml::Log::Message(Rml::Log::LT_ERROR, "%s", id.error().to_string().c_str());
        return 0;
    }
    return id->index;
}

Rml::TextureHandle RmlRender::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i size) {
    ++letters_;
    if (renderer_ == nullptr) {
        return kNoTexture;
    }
    assets::Picture picture{
        .width = static_cast<uint32_t>(size.x), .height = static_cast<uint32_t>(size.y), .rgba = {}};
    picture.rgba.reserve(source.size());
    for (size_t i = 0; i + 3 < source.size(); i += 4) {
        const std::array<uint8_t, 4> texel = straight(source[i], source[i + 1], source[i + 2], source[i + 3]);
        picture.rgba.insert(picture.rgba.end(), texel.begin(), texel.end());
    }
    const Result<render::TextureId> id = renderer_->add_texture("ui_letters", picture);
    if (!id) {
        Rml::Log::Message(Rml::Log::LT_ERROR, "%s", id.error().to_string().c_str());
        return 0;
    }
    return id->index;
}

void RmlRender::ReleaseTexture(Rml::TextureHandle texture) {
    // Another document may have drawn with it in this same frame.
    if (texture != kNoTexture) {
        released_.push_back({static_cast<uint32_t>(texture)});
    }
}

void RmlRender::EnableScissorRegion(bool enable) {
    if (!enable) {
        scissor_.reset();
    }
}

void RmlRender::SetScissorRegion(Rml::Rectanglei region) {
    const auto x = static_cast<int32_t>(origin_.x);
    const auto y = static_cast<int32_t>(origin_.y);
    scissor_ = render::UiClip{.left = x + region.Left(),
                              .top = y + region.Top(),
                              .right = x + region.Right(),
                              .bottom = y + region.Bottom()};
}

void RmlRender::SetTransform(const Rml::Matrix4f* transform) {
    static_assert(std::is_same_v<Rml::Matrix4f, Rml::ColumnMajorMatrix4f>, "as in GLM");
    transform_.reset();
    if (transform != nullptr) {
        std::memcpy(static_cast<void*>(&transform_.emplace()), transform->data(), sizeof(Mat4));
    }
}

void RmlRender::EnableClipMask(bool enable) {
    if (enable) {
        Rml::Log::Message(Rml::Log::LT_ERROR,
                          "The engine only cuts content along straight edges: an element that hides what "
                          "overflows cannot have round corners or be turned");
    }
}

Rml::LayerHandle RmlRender::PushLayer() {
    Rml::Log::Message(Rml::Log::LT_ERROR, "The engine does not draw 'box-shadow', 'filter', "
                                          "'backdrop-filter' nor 'mask-image'");
    return 0;
}

Rml::CompiledFilterHandle RmlRender::CompileFilter(const Rml::String& name,
                                                   const Rml::Dictionary& /*parameters*/) {
    Rml::Log::Message(Rml::Log::LT_ERROR, "The engine does not draw the filter '%s'", name.c_str());
    return 0;
}

Rml::CompiledShaderHandle RmlRender::CompileShader(const Rml::String& name,
                                                   const Rml::Dictionary& /*parameters*/) {
    Rml::Log::Message(Rml::Log::LT_ERROR,
                      "The engine does not draw '%s'; use 'horizontal-gradient' or 'vertical-gradient'",
                      name.c_str());
    return 0;
}

} // namespace nr::ui
