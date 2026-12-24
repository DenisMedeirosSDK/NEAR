#include "render/pipelines.h"

#include "core/assert.h"

#include <utility>

namespace nr::render {

Result<Pipelines> Pipelines::create(rhi::Device& device, rhi::PipelineDesc desc) {
    Pipelines pipelines;
    pipelines.device_ = &device;
    for (size_t i = 0; i < kCounts.size(); ++i) {
        if ((device.sample_counts() & kCounts[i]) == 0) {
            continue;
        }
        desc.samples = kCounts[i];
        const Result<VkPipeline> pipeline = device.create_pipeline(desc);
        if (!pipeline) {
            return std::unexpected(pipeline.error());
        }
        pipelines.all_[i] = *pipeline;
    }
    return pipelines;
}

Pipelines::Pipelines(Pipelines&& other) noexcept
    : device_(other.device_)
    , all_(std::exchange(other.all_, {})) {}

Pipelines& Pipelines::operator=(Pipelines&& other) noexcept {
    std::swap(device_, other.device_);
    std::swap(all_, other.all_);
    return *this;
}

Pipelines::~Pipelines() {
    for (VkPipeline pipeline : all_) {
        if (pipeline != VK_NULL_HANDLE) {
            device_->destroy(pipeline);
        }
    }
}

VkPipeline Pipelines::get(VkSampleCountFlagBits samples) const {
    for (size_t i = 0; i < kCounts.size(); ++i) {
        if (kCounts[i] == samples && all_[i] != VK_NULL_HANDLE) {
            return all_[i];
        }
    }
    NR_ASSERT(false, "there is no pipeline for {} samples", static_cast<uint32_t>(samples));
    return VK_NULL_HANDLE;
}

} // namespace nr::render
