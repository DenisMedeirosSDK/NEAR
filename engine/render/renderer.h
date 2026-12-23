#pragma once

// Draws frames, to a window or to a picture. Both go through the same images and passes, so `near shot` shows
// what the player sees. Vulkan stays inside the module: callers only see this class.

#include "assets/mesh.h"
#include "assets/model.h"
#include "assets/picture.h"
#include "core/error.h"
#include "platform/platform.h"
#include "render/frame.h"

#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace nr::render {

struct RendererDesc {
    // Both or neither. The window must have been created with WindowDesc::vulkan, and outlive the renderer.
    // Without them there is only capture().
    const platform::Platform* platform = nullptr;
    const platform::Window* window = nullptr;
    // Where the driver's compiled pipelines are kept between runs. Empty: nowhere.
    std::filesystem::path pipeline_cache;
};

class Renderer {
public:
    static Result<Renderer> create(const RendererDesc& desc);

    Renderer(Renderer&&) noexcept;
    Renderer& operator=(Renderer&&) noexcept;
    ~Renderer();

    // As the driver spells it, such as "NVIDIA GeForce GTX 1060 6GB".
    std::string_view gpu() const;

    // While loading. The ids are valid as long as the renderer lives.
    Result<MeshId> add_mesh(std::string_view name, const assets::MeshData& mesh);
    // sRGB color; the smaller mips are made here.
    Result<TextureId> add_texture(std::string_view name, const assets::Picture& picture);
    Result<MaterialId> add_material(const Material& material);
    // Its meshes, pictures and materials.
    Result<std::vector<Part>> add_model(std::string_view name, const assets::Model& model);

    // The window's size in pixels changed.
    void resize(platform::Extent size);

    // Draws to the window. False when there was nothing to draw to, such as in a minimized window.
    Result<bool> draw(const Frame& frame);

    // Draws to a picture and waits for it.
    Result<assets::Picture> capture(const Frame& frame, platform::Extent size);

private:
    struct Impl;

    explicit Renderer(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;
};

} // namespace nr::render
