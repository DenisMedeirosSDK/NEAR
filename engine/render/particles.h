#pragma once

// Internal to engine/render: draws Frame::particles in every view, over the opaque scene and hidden by it.

#include "render/frame.h"
#include "render/frame_data.h"
#include "render/pipelines.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nr::render {

// The farthest first, as what is transparent must be drawn. `distances` are from the camera, along where it
// looks, and `order` comes out with the index of each. Differences under a thousandth of the distance do not
// count. `spare` is memory to reuse.
void sort_far_first(std::span<const float> distances, std::vector<uint32_t>& order,
                    std::vector<uint32_t>& spare);

class Particles {
public:
    static Result<std::unique_ptr<Particles>> create(rhi::Device& device, VkFormat color, VkFormat depth);

    Particles(const Particles&) = delete;
    Particles& operator=(const Particles&) = delete;
    ~Particles();

    // Its own when created, and another one when it is reloaded. On failure the old one stays.
    Result<void> set_shader(std::span<const uint32_t> code);

    // `views` are the constants that Scene wrote for each view that is drawn (Scene::view_addresses).
    Result<void> prepare(const Frame& frame, uint32_t slot, VkExtent2D extent,
                         std::span<const VkDeviceAddress> views);
    void draw(VkCommandBuffer commands, VkSampleCountFlagBits samples) const;

    bool empty() const { return drawn_ == 0; }

    // How many a view draws, in the order of `views`.
    uint32_t count(size_t view) const { return view < views_.size() ? views_[view].count : 0; }

private:
    struct ViewDraw {
        VkRect2D rect{};
        VkDeviceAddress view = 0;
        VkDeviceAddress visible = 0;
        uint32_t count = 0;
    };

    explicit Particles(rhi::Device& device)
        : device_(device)
        , memory_(device, "particles_frame_data") {}

    rhi::Device& device_;
    FrameMemory memory_;
    VkFormat color_ = VK_FORMAT_UNDEFINED;
    VkFormat depth_ = VK_FORMAT_UNDEFINED;
    Pipelines pipelines_;
    std::vector<ViewDraw> views_;
    VkDeviceAddress particles_ = 0;
    uint32_t drawn_ = 0; // in every view together
    // Reused between frames.
    std::vector<uint32_t> visible_;
    std::vector<float> distances_;
    std::vector<uint32_t> order_;
    std::vector<uint32_t> spare_;
};

} // namespace nr::render
