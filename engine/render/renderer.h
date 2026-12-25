#pragma once

// Draws frames, to a window or to a picture. Both go through the same images and passes, so `near shot` shows
// what the player sees. Vulkan stays inside the module: callers only see this class.

#include "assets/mesh.h"
#include "assets/model.h"
#include "assets/picture.h"
#include "assets/texture.h"
#include "core/error.h"
#include "platform/platform.h"
#include "render/frame.h"

#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace nr::render {

struct RendererDesc {
    // Both or neither. The window must have been created with WindowDesc::vulkan, and outlive the renderer.
    // Without them there are only capture() and draw_unseen().
    const platform::Platform* platform = nullptr;
    const platform::Window* window = nullptr;
    // Where the driver's compiled pipelines are kept between runs. Empty: nowhere.
    std::filesystem::path pipeline_cache;
};

// What the tools' interface needs from the window in this frame.
struct UiWants {
    bool mouse = false; // the pointer is over it: a click is not for what is behind
    bool text = false;  // a field is being typed into: for Window::accept_text, and keys are not shortcuts
    platform::Cursor cursor = platform::Cursor::Arrow;
};

struct GpuTime {
    const char* pass = nullptr;
    double milliseconds = 0.0;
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
    Result<MeshId> add_mesh(std::string_view name, const assets::Mesh& mesh);
    // sRGB color; the smaller mips are made here.
    Result<TextureId> add_texture(std::string_view name, const assets::Picture& picture);
    // Compressed by engine/cook, with its mips.
    Result<TextureId> add_texture(std::string_view name, const assets::Texture& texture);
    Result<MaterialId> add_material(const Material& material);
    // Its meshes, textures and materials.
    Result<std::vector<Part>> add_model(std::string_view name, const assets::Model& model);

    // Reloading during the game, which stalls the frame. What an id names is replaced; when the new one is
    // not valid, the old one stays.
    Result<void> replace_texture(TextureId id, std::string_view name, const assets::Texture& texture);
    Result<void> replace_material(MaterialId id, const Material& material);
    // `name` is the one of a file in engine/render/shaders/, and `spirv` what slangc made of it.
    Result<void> replace_shader(std::string_view name, std::span<const uint32_t> spirv);
    // No frame may use it from here on, nor a material.
    void remove_texture(TextureId id);
    // What add_model gave. No frame may use it from here on.
    void remove_model(std::span<const Part> parts);

    // The window's size in pixels changed.
    void resize(platform::Extent size);

    // Starts a frame of the debug interface: until the next draw() or capture(), which shows it, call ImGui
    // directly. Without this call there is none, and it costs nothing. The first font is the one of tools;
    // the last has 64 pixels, for text over the game. `typing` must have every change of the keys since the
    // last call, or none ever. The clipboard is the system's when there is a window.
    void begin_ui(const platform::Mouse& mouse, platform::Extent size, float seconds,
                  const platform::Typing& typing = {});
    // Between begin_ui() and the frame's draw(), after the interface was described. What the pointer is over
    // and which field has the keyboard are the ones of the frame before.
    UiWants ui_wants() const;

    // What each pass took on the GPU in the last frame it finished, "frame" being the whole. Empty before
    // that.
    std::vector<GpuTime> gpu_times() const;

    // How many meshes the last frame moved to a pose: only those that some view or shadow shows.
    size_t meshes_posed() const;

    // What each view of the last frame drew.
    std::vector<ViewStats> view_stats() const;

    // Video memory taken by the engine: textures, meshes, targets and buffers.
    uint64_t gpu_memory_bytes() const;
    // Of lamps, in the last frame. None when nothing moved near them.
    size_t shadow_tiles_drawn() const;

    // What the CPU took to cull and record the last frame, without waiting for the GPU or the window.
    double record_milliseconds() const;

    // Draws to the window. False when there was nothing to draw to, such as in a minimized window.
    Result<bool> draw(const Frame& frame);

    // Draws what nobody sees, with frames in flight as in a window: to measure. A GPU that waits between
    // frames, as with capture(), lowers its clock, and the times say more about that than about the frame.
    Result<void> draw_unseen(const Frame& frame, platform::Extent size);

    // Draws to a picture and waits for it.
    Result<assets::Picture> capture(const Frame& frame, platform::Extent size);

private:
    struct Impl;

    explicit Renderer(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;
};

} // namespace nr::render
