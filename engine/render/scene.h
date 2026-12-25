#pragma once

// Internal to engine/render: what is loaded on the GPU, and how a Frame is drawn with it.

#include "assets/mesh.h"
#include "assets/picture.h"
#include "assets/texture.h"
#include "render/clusters.h"
#include "render/frame.h"
#include "render/frame_data.h"
#include "render/pipelines.h"
#include "render/ranges.h"
#include "render/shadows.h"
#include "render/skin.h"
#include "render/sun.h"
#include "rhi/device.h"

#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace nr::render {

class Scene {
public:
    // `color` and `depth` are the formats of the targets.
    static Result<std::unique_ptr<Scene>> create(rhi::Device& device, VkFormat color, VkFormat depth);

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    ~Scene();

    Result<MeshId> add_mesh(std::string_view name, const assets::Mesh& mesh);
    Result<TextureId> add_texture(std::string_view name, const assets::Picture& picture);
    Result<TextureId> add_texture(std::string_view name, const assets::Texture& texture);
    Result<MaterialId> add_material(const Material& material);

    // Reloading. The ids stay, and on failure what they name too. All of these wait for the GPU.
    Result<void> set_shader(std::span<const uint32_t> code);
    Result<void> replace_texture(TextureId id, std::string_view name, const assets::Texture& texture);
    Result<void> replace_material(MaterialId id, const Material& material);
    // The meshes, their materials and the textures of those. Nothing else may use them, and no frame may name
    // them again.
    void remove(std::span<const Part> parts);
    void remove_texture(TextureId id);

    // Writes the frame's data to the copy that belongs to `slot` (Frames::slot), and decides what each view
    // draws.
    Result<void> prepare(const Frame& frame, uint32_t slot, VkExtent2D extent);

    // What the last prepare() needs moved before anything is drawn.
    std::span<const SkinJob> skin_jobs() const { return skin_jobs_; }

    // The index of the image where draw_shadows() draws, for the shader.
    void use_shadow_atlas(uint32_t texture) { atlas_ = texture; }

    // The same for the image where draw_sun() draws, of sun_atlas_extent().
    void use_sun_atlas(uint32_t texture) { sun_atlas_ = texture; }

    // Whether the last prepare() found shadows to redraw, and how many tiles.
    size_t shadow_tiles_to_draw() const { return shadow_views_.size(); }

    // Inside vkCmdBeginRendering on the atlas, without clearing it.
    void draw_shadows(VkCommandBuffer commands) const;

    bool sun_has_shadow() const { return !sun_views_.empty(); }

    // On the sun's atlas, cleared.
    void draw_sun(VkCommandBuffer commands) const;

    // What the target must be cleared to: with several views, the black line between them.
    VkClearColorValue background() const;
    // Inside vkCmdBeginRendering: every view, each on its own rectangle.
    // First only the depth, so that draw() shades each pixel once however many meshes cover it.
    void draw_depth(VkCommandBuffer commands, VkSampleCountFlagBits samples) const;
    void draw(VkCommandBuffer commands, VkSampleCountFlagBits samples) const;

    // Where the last prepare() wrote what each view knows about the light (shaders/view.slang), for other
    // passes. Only of the views that have pixels.
    std::vector<VkDeviceAddress> view_addresses() const;

    // Of the last prepare().
    std::vector<ViewStats> stats() const;

private:
    struct Mesh {
        uint32_t first_lod = 0; // in lods_
        uint32_t lod_count = 0; // 0 when it was removed
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        uint32_t vertex_count = 0;
        int32_t first_vertex = 0;
        uint32_t first_skin = 0;
        uint32_t skin_count = 0; // 0 when it does not move
        assets::Cube cube;
        assets::Sphere bounds;
        Mat4 from_cube{1.f}; // undoes the packing of positions
        Vec4 uv_range{0.f};  // lowest, then size
    };

    struct ViewDraw {
        VkRect2D rect{};
        VkDeviceAddress view = 0;
        VkDeviceAddress visible = 0;
        VkDeviceSize commands = 0; // offset in the frame's buffer
        uint32_t command_count = 0;
        ViewStats stats;
    };

    explicit Scene(rhi::Device& device);

    // Who looks at the scene: a camera, a lamp or the sun.
    struct Eye {
        Mat4 to_clip{1.f};
        const Camera* camera = nullptr;        // null without perspective
        float pixels_per_meter = 0.f;          // when there is no camera
        const assets::Sphere* reach = nullptr; // nothing outside it matters
        bool shadow = false;                   // shows only what stops the light
    };

    // Writes one view at `offset` of the frame's buffer, after its constants: what it shows and the commands.
    // Also marks in seen_ what it shows.
    ViewDraw write_view(const Frame& frame, const Eye& eye, const VkRect2D& rect, const rhi::Buffer& buffer,
                        VkDeviceSize offset);
    // Writes cascades_, of the view number `row`: the table for the shader at `table`, whose address it
    // returns, and what each shows from `offset` on.
    VkDeviceAddress write_cascades(const Frame& frame, uint32_t row, const rhi::Buffer& buffer,
                                   VkDeviceSize table, VkDeviceSize offset);
    void draw_views(VkCommandBuffer commands, VkPipeline pipeline, std::span<const ViewDraw> views) const;

    Result<void> write_material(uint32_t index, const Material& material);
    Result<rhi::ImageHandle> make_image(std::string_view name, const assets::Texture& texture);
    // Keeps the image until its texture is replaced or removed.
    Result<TextureId> bind(rhi::ImageHandle image);

    rhi::Device& device_;
    VkFormat color_ = VK_FORMAT_UNDEFINED;
    VkFormat depth_ = VK_FORMAT_UNDEFINED;
    Pipelines depth_only_;
    Pipelines opaque_;
    rhi::BufferHandle vertices_;
    rhi::BufferHandle indices_;
    rhi::BufferHandle materials_;
    rhi::BufferHandle skins_;
    Ranges skin_ranges_;
    Ranges vertex_ranges_;
    Ranges index_ranges_;
    Ranges material_ranges_;
    Ranges lod_ranges_;
    std::vector<Mesh> meshes_;
    std::vector<uint32_t> free_meshes_;
    std::vector<assets::Lod> lods_;        // of every mesh; the ranges are in indices_
    std::vector<Material> material_list_;  // as given, by id
    std::vector<rhi::ImageHandle> images_; // by the index of the texture

    // Instances, and per view its constants, visible list and commands.
    FrameMemory memory_;
    // What prepare() left for draw().
    std::vector<ViewDraw> views_;
    std::vector<ViewDraw> shadow_views_; // only the ones to redraw
    std::vector<ViewDraw> sun_views_;
    std::vector<Cascade> cascades_; // of the view being written
    uint32_t sun_atlas_ = 0;
    ShadowCache shadows_;
    uint32_t atlas_ = 0;
    VkClearColorValue sky_{};
    uint64_t geometry_ = 0; // changes with the meshes and the shader
    VkBuffer frame_buffer_ = VK_NULL_HANDLE;
    VkDeviceAddress instances_ = 0;
    // Reused between frames.
    std::vector<assets::Sphere> bounds_;
    std::vector<uint32_t> lod_of_instance_; // in lods_, or none when the view does not show it
    std::vector<uint32_t> visible_per_lod_;
    std::vector<SkinJob> skin_jobs_;
    std::vector<uint32_t> posed_;         // the instance of each job
    std::vector<bool> seen_;              // by instance: whether anyone draws it
    std::vector<LightClusters> clusters_; // by view
};

} // namespace nr::render
