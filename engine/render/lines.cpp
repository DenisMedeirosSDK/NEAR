#include "render/lines.h"

#include "render/shaders.h"
#include "rhi/commands.h"

namespace nr::render {

namespace {

// Mirrors of the structures in shaders/lines.slang.
struct LineVertex {
    Vec4 position;
    Vec4 color;
};

struct Constants {
    Mat4 world_to_clip;
    VkDeviceAddress vertices;
    float brightness;
};

static_assert(sizeof(Constants) <= rhi::kPushConstantBytes);

constexpr float kHiddenBrightness = 0.3f;

} // namespace

Result<std::unique_ptr<Lines>> Lines::create(rhi::Device& device, VkFormat color, VkFormat depth) {
    std::unique_ptr<Lines> lines(new Lines(device));
    rhi::PipelineDesc desc{.name = "lines",
                           .code = shaders::lines(),
                           .color = color,
                           .depth = depth,
                           .topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
                           .cull = VK_CULL_MODE_NONE,
                           .depth_write = false};
    const Result<VkPipeline> visible = device.create_pipeline(desc);
    if (!visible) {
        return std::unexpected(visible.error());
    }
    lines->visible_ = *visible;
    desc.name = "lines_hidden";
    desc.depth_compare = VK_COMPARE_OP_LESS;
    const Result<VkPipeline> hidden = device.create_pipeline(desc);
    if (!hidden) {
        return std::unexpected(hidden.error());
    }
    lines->hidden_ = *hidden;
    return lines;
}

Lines::~Lines() {
    for (VkPipeline pipeline : {visible_, hidden_}) {
        if (pipeline != VK_NULL_HANDLE) {
            device_.destroy(pipeline);
        }
    }
}

Result<void> Lines::prepare(const Frame& frame, uint32_t slot, VkExtent2D extent) {
    views_.clear();
    vertex_count_ = 0;
    if (frame.lines.empty()) {
        return {};
    }
    const Result<rhi::Buffer> buffer = memory_.reserve(slot, frame.lines.size() * 2 * sizeof(LineVertex));
    if (!buffer) {
        return std::unexpected(buffer.error());
    }
    auto* vertices = static_cast<LineVertex*>(buffer->mapped);
    for (const Line& line : frame.lines) {
        *vertices++ = {.position = Vec4(line.from, 1.f), .color = Vec4(line.color, 1.f)};
        *vertices++ = {.position = Vec4(line.to, 1.f), .color = Vec4(line.color, 1.f)};
    }
    vertices_ = buffer->address;
    vertex_count_ = static_cast<uint32_t>(frame.lines.size() * 2);
    for (const View& view : frame.views) {
        const VkRect2D rect = pixels(view.rect, extent);
        if (rect.extent.width > 0 && rect.extent.height > 0) {
            views_.push_back({.rect = rect, .world_to_clip = world_to_clip(view.camera, aspect_of(rect))});
        }
    }
    return {};
}

void Lines::draw(VkCommandBuffer commands) const {
    for (const bool hidden : {true, false}) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, hidden ? hidden_ : visible_);
        for (const ViewDraw& view : views_) {
            rhi::set_view_rect(commands, view.rect);
            const Constants constants{.world_to_clip = view.world_to_clip,
                                      .vertices = vertices_,
                                      .brightness = hidden ? kHiddenBrightness : 1.f};
            vkCmdPushConstants(commands, device_.pipeline_layout(), VK_SHADER_STAGE_ALL, 0, sizeof(constants),
                               &constants);
            vkCmdDraw(commands, vertex_count_, 1, 0, 0);
        }
    }
}

} // namespace nr::render
