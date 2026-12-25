#pragma once

// Internal to engine/ui: receives what RmlUi draws and writes it as flat triangles (render/ui.h).

#include "render/ui.h"

#include <RmlUi/Core/RenderInterface.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace nr::render {
class Renderer;
} // namespace nr::render

namespace nr::ui {

class RmlRender final : public Rml::RenderInterface {
public:
    RmlRender(std::filesystem::path cooked, render::Renderer* renderer)
        : cooked_(std::move(cooked))
        , renderer_(renderer) {}

    ~RmlRender() override;

    // What is drawn until end() goes to `out`, moved by `x` and `y` and cut at `clip`.
    void begin(render::UiLayer& out, int32_t x, int32_t y, const render::UiClip& clip);

    void end() { out_ = nullptr; }

    // Destroys the textures given up before the last frame was sent to the GPU.
    void release_textures();

    // Boxes and lines of text turned into triangles so far.
    uint64_t geometries() const { return geometries_; }

    // Alphabets drawn so far. Large ones take tens of milliseconds.
    uint64_t letters() const { return letters_; }

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override;
    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                        Rml::TextureHandle texture) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String& source) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i size) override;
    void ReleaseTexture(Rml::TextureHandle texture) override;
    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;
    void SetTransform(const Rml::Matrix4f* transform) override;

    // What the engine does not draw, and says so.
    void EnableClipMask(bool enable) override;
    Rml::LayerHandle PushLayer() override;
    Rml::CompiledFilterHandle CompileFilter(const Rml::String& name,
                                            const Rml::Dictionary& parameters) override;
    Rml::CompiledShaderHandle CompileShader(const Rml::String& name,
                                            const Rml::Dictionary& parameters) override;

private:
    render::UiClip clip() const;

    std::filesystem::path cooked_;
    render::Renderer* renderer_ = nullptr;
    render::UiLayer* out_ = nullptr;
    Vec2 origin_{0.f};
    render::UiClip bounds_;
    std::optional<render::UiClip> scissor_;
    std::optional<Mat4> transform_;
    std::vector<render::TextureId> released_;
    uint64_t geometries_ = 0;
    uint64_t letters_ = 0;
};

} // namespace nr::ui
