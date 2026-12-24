#pragma once

// Internal to engine/render. A pass declares the images it draws to and reads, and the barriers come from
// that: nobody writes one by hand. Passes run in the order of the calls (Renderer::Impl::record), which is
// the whole frame.
//
//   passes.run({.name = "tonemap", .extent = extent, .color = {.target = &output, .clear = kBlack},
//               .uses = {{light, rhi::use::kSampled}}},
//              [&](VkCommandBuffer commands) { ...draws... });

#include "rhi/commands.h"
#include "rhi/gpu_timer.h"

#include <initializer_list>
#include <optional>

namespace nr::render {

// An image that passes share, and how it was used last, also in the frame before.
struct Target {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    rhi::ImageUse last;
};

// What the image is drawn to as.
struct Attachment {
    Target* target = nullptr;
    // Without it, the pass draws over what is there.
    std::optional<VkClearValue> clear;
    // False when no later pass reads it, which saves writing it to memory.
    bool keep = true;
};

// Any other use, such as sampling or copying.
struct Use {
    Target& target;
    rhi::ImageUse use;
    // Everything is written, so what was there does not matter.
    bool overwrite = false;
};

struct PassDesc {
    const char* name; // a literal; also names the pass in GPU times and tools
    VkExtent2D extent{};
    Attachment color;
    Attachment depth;
    std::initializer_list<Use> uses;
};

// What must be waited for before `next`, given how the image was used last. Nothing when `last` already
// covers it. `last` becomes what the pass after this one starts from.
std::optional<rhi::ImageUse> advance(rhi::ImageUse& last, const rhi::ImageUse& next, bool overwrite);

class Passes {
public:
    Passes(VkCommandBuffer commands, rhi::GpuTimer& timer)
        : commands_(commands)
        , timer_(timer) {}

    template <class Record>
    void run(const PassDesc& desc, Record&& record) {
        const rhi::GpuZone zone(timer_, commands_, desc.name);
        begin(desc);
        record(commands_);
        end(desc);
    }

private:
    void begin(const PassDesc& desc);
    void end(const PassDesc& desc);

    VkCommandBuffer commands_;
    rhi::GpuTimer& timer_;
};

} // namespace nr::render
