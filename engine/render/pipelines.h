#pragma once

// Internal to engine/render: the pipelines of a pass whose targets have several samples per pixel, one for
// each number of samples a frame may ask for (assets::Quality::samples).

#include "rhi/device.h"

#include <array>
#include <cstddef>

namespace nr::render {

class Pipelines {
public:
    Pipelines() = default;
    // `desc.samples` is filled in.
    static Result<Pipelines> create(rhi::Device& device, rhi::PipelineDesc desc);

    Pipelines(Pipelines&& other) noexcept;
    Pipelines& operator=(Pipelines&& other) noexcept;
    ~Pipelines();

    VkPipeline get(VkSampleCountFlagBits samples) const;

private:
    static constexpr std::array kCounts{VK_SAMPLE_COUNT_1_BIT, VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT,
                                        VK_SAMPLE_COUNT_8_BIT};

    rhi::Device* device_ = nullptr;
    std::array<VkPipeline, kCounts.size()> all_{}; // null where the GPU does not support it
};

} // namespace nr::render
