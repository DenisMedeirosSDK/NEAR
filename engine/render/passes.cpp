#include "render/passes.h"

#include "core/assert.h"

#include <array>
#include <span>

namespace nr::render {

namespace {

constexpr VkAccessFlags2 kWrites = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
                                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                   VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;

class Barriers {
public:
    void add(Target& target, const rhi::ImageUse& next, bool overwrite) {
        if (target.image == VK_NULL_HANDLE) {
            return; // nothing asked for it so far, and no shader reads it
        }
        if (const std::optional<rhi::ImageUse> from = advance(target.last, next, overwrite)) {
            NR_ASSERT(count_ < all_.size(), "a pass uses more than {} images", all_.size());
            all_[count_++] = rhi::image_barrier(target.image, *from, target.last, target.aspect);
        }
    }

    std::span<const VkImageMemoryBarrier2> all() const { return std::span(all_).first(count_); }

private:
    std::array<VkImageMemoryBarrier2, 8> all_{};
    size_t count_ = 0;
};

VkRenderingAttachmentInfo info_of(const Attachment& attachment) {
    return {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = attachment.target->view,
            .imageLayout = attachment.target->last.layout,
            .loadOp = attachment.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
            .storeOp = attachment.keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .clearValue = attachment.clear.value_or(VkClearValue{})};
}

} // namespace

std::optional<rhi::ImageUse> advance(rhi::ImageUse& last, const rhi::ImageUse& next, bool overwrite) {
    rhi::ImageUse from = last;
    const bool reads_only = ((last.access | next.access) & kWrites) == 0;
    if (reads_only && last.layout == next.layout && !overwrite) {
        // The barrier of the first read is enough for others at the same stages.
        const bool covered =
            (next.stage & ~last.stage) == 0 && (next.access & ~last.access) == 0 && last.stage != 0;
        // The next write waits for every reader.
        last.stage |= next.stage;
        last.access |= next.access;
        if (covered) {
            return std::nullopt;
        }
        return from;
    }
    if (overwrite) {
        from.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    last = next;
    return from;
}

void Passes::begin(const PassDesc& desc) {
    Barriers needed;
    for (const Use& use : desc.uses) {
        needed.add(use.target, use.use, use.overwrite);
    }
    if (desc.color.target != nullptr) {
        needed.add(*desc.color.target, rhi::use::kColorTarget, desc.color.clear.has_value());
    }
    if (desc.depth.target != nullptr) {
        needed.add(*desc.depth.target, rhi::use::kDepthTarget, desc.depth.clear.has_value());
    }
    rhi::barriers(commands_, needed.all());
    if (desc.color.target == nullptr && desc.depth.target == nullptr) {
        return;
    }
    VkRenderingAttachmentInfo color{};
    VkRenderingAttachmentInfo depth{};
    VkRenderingInfo rendering{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {.extent = desc.extent}, .layerCount = 1};
    if (desc.color.target != nullptr) {
        color = info_of(desc.color);
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
    }
    if (desc.depth.target != nullptr) {
        depth = info_of(desc.depth);
        rendering.pDepthAttachment = &depth;
    }
    vkCmdBeginRendering(commands_, &rendering);
}

void Passes::end(const PassDesc& desc) {
    if (desc.color.target != nullptr || desc.depth.target != nullptr) {
        vkCmdEndRendering(commands_);
    }
}

} // namespace nr::render
