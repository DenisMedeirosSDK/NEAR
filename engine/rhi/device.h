#pragma once

// Vulkan instance, GPU choice, device and queue (docs/ARQUITETURA.md, section 8). The engine refuses to start
// on a GPU without the base features, and the error names each one that is missing.
//
//   nr::Result<std::unique_ptr<nr::rhi::Device>> device = nr::rhi::Device::create({});
//   device->set_name(buffer, "shadow_atlas");

#include "core/error.h"
#include "rhi/pipeline.h"
#include "rhi/resources.h"
#include "rhi/vulkan.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nr::rhi {

struct DeviceDesc {
    // Validation layers with synchronization validation. Off in ship, where the layers are not installed.
    bool validation = NR_ASSERTS != 0;
    // A validation error ends the process like a failed NR_ASSERT, so a test cannot pass with one.
    bool abort_on_validation_error = true;
    // Instance extensions the window system needs (platform::vulkan_instance_extensions); empty to render
    // without a window.
    std::vector<std::string> instance_extensions;
    // Adds VK_KHR_swapchain, to present to a window.
    bool presentation = false;
    // Part of the GPU's name, case ignored, to choose one when several qualify. Empty: the best one.
    std::string gpu;
    // File with the driver's compiled pipelines, read now and written after loading. Empty: none.
    std::filesystem::path pipeline_cache;
};

// What a GPU offers of the base features. Filled from the driver, or by hand in tests.
struct FeatureSupport {
    uint32_t api_version = 0;
    bool dynamic_rendering = false;
    bool synchronization2 = false;
    bool maintenance4 = false;
    bool timeline_semaphore = false;
    bool buffer_device_address = false;
    bool descriptor_indexing = false;
    bool runtime_descriptor_array = false;
    bool partially_bound = false;
    bool variable_descriptor_count = false;
    bool update_after_bind_sampled_image = false;
    bool update_after_bind_storage_buffer = false;
    bool update_unused_while_pending = false;
    bool nonuniform_sampled_image_indexing = false;
    bool draw_indirect_count = false;
    bool multi_draw_indirect = false;
    bool draw_indirect_first_instance = false;
    bool sampler_anisotropy = false;
    bool texture_compression_bc = false;
    bool shader_draw_parameters = false;
    bool swapchain = false; // the extension; required only with DeviceDesc::presentation
};

// Names of the missing base features, empty when the GPU qualifies.
std::vector<std::string> missing_features(const FeatureSupport& support, bool presentation);

// The fewest samples per pixel that are supported and not fewer than wanted, or the most there are.
VkSampleCountFlagBits nearest_samples(VkSampleCountFlags supported, uint32_t wanted);

struct GpuInfo {
    std::string name;
    std::string type; // "discrete", "integrated", "virtual", "cpu" or "other"
    std::string driver;
    uint32_t api_version = 0;
};

// Binary semaphores around a submission, for the swapchain. The timeline is always signaled.
struct SubmitSync {
    VkSemaphore wait = VK_NULL_HANDLE;
    VkSemaphore signal = VK_NULL_HANDLE;
    VkPipelineStageFlags2 wait_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
};

class Device {
public:
    static Result<std::unique_ptr<Device>> create(const DeviceDesc& desc);

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    ~Device();

    VkInstance instance() const { return instance_; }

    VkPhysicalDevice physical_device() const { return physical_device_; }

    VkDevice device() const { return device_; }

    // One queue does graphics, compute and transfer.
    VkQueue queue() const { return queue_; }

    uint32_t queue_family() const { return queue_family_; }

    const GpuInfo& gpu() const { return gpu_; }

    // For images that are drawn to and then read, with color or with depth.
    VkSampleCountFlags sample_counts() const { return sample_counts_; }

    bool validation() const { return messenger_ != VK_NULL_HANDLE; }

    // Errors reported by the validation layers so far (when they do not abort).
    uint32_t validation_errors() const { return validation_errors_.load(); }

    // Resources live until destroy() or the end of the Device.
    Result<BufferHandle> create_buffer(const BufferDesc& desc);
    Result<ImageHandle> create_image(const ImageDesc& desc);

    const Buffer& get(BufferHandle handle) const { return buffers_.get(handle); }

    const Image& get(ImageHandle handle) const { return images_.get(handle); }

    // The caller destroys it.
    Result<VkPipeline> create_pipeline(const PipelineDesc& desc);
    // Of the entry point compute_main.
    Result<VkPipeline> create_compute_pipeline(std::string_view name, std::span<const uint32_t> code);

    // Shared by every pipeline: kPushConstantBytes of push constants, visible to every stage, and the global
    // set of textures and samplers.
    VkPipelineLayout pipeline_layout() const { return pipeline_layout_; }

    // Makes an image with VK_IMAGE_USAGE_SAMPLED_BIT readable by every shader, as textures[index]. Before
    // destroying the image, give the index back: it is reused once no frame in flight can read it.
    Result<uint32_t> bind_texture(ImageHandle image);
    void unbind_texture(uint32_t index);
    // Another image in the same index, for what is reloaded. Waits for the GPU.
    void rebind_texture(uint32_t index, ImageHandle image);

    // Once per command buffer, before drawing.
    void bind_globals(VkCommandBuffer commands) const;

    // While loading: copies through a staging buffer and waits. The buffer needs TRANSFER_DST; the image
    // needs TRANSFER_DST and TRANSFER_SRC, and ends ready to be sampled, with every mip made from the first.
    Result<void> upload(BufferHandle buffer, VkDeviceSize offset, std::span<const std::byte> bytes);
    Result<void> upload(ImageHandle image, std::span<const std::byte> texels);
    // The same with every mip given, from the largest on; TRANSFER_SRC is not needed.
    Result<void> upload(ImageHandle image, std::span<const std::span<const std::byte>> mips);

    // Everything the game needs is loaded: the pipeline cache is saved, and creating another pipeline is
    // logged as an error, because it stalls the frame.
    void end_loading();

    // To reload something during the game, stall included.
    void begin_loading() { loading_ = true; }

    // The handle dies now; the memory is freed by collect() after the GPU finishes the next submission, so
    // the commands being recorded may still use it.
    void destroy(BufferHandle handle);
    void destroy(ImageHandle handle);
    void destroy(VkPipeline pipeline);

    // Taken from the GPU's own memory.
    uint64_t gpu_memory_bytes() const;

    // Destroyed but not yet freed.
    size_t pending_destruction() const { return retired_.size(); }

    // The GPU's timeline: every submission gets the next number, and completed() is the last one finished.
    uint64_t submit(VkCommandBuffer commands, const SubmitSync& sync = {});
    uint64_t completed() const;
    void wait(uint64_t value) const;

    // Frees what the GPU no longer uses. Once per frame (rhi::Frames does it).
    void collect();
    void wait_idle();

    // The validation layers and tools such as RenderDoc show this name instead of an address.
    void set_name(VkObjectType type, uint64_t handle, std::string_view name) const;

    template <class Handle>
    void set_name(Handle handle, std::string_view name) const;

    // The commands in between belong to the pass `name`, in the same messages and tools.
    void begin_label(VkCommandBuffer commands, const char* name) const;
    void end_label(VkCommandBuffer commands) const;

private:
    // Something destroyed that the GPU may still be using.
    struct Retired {
        VkObjectType type = VK_OBJECT_TYPE_UNKNOWN;
        uint64_t object = 0;
        VmaAllocation allocation = VK_NULL_HANDLE;
        uint64_t after = 0; // timeline value
    };

    Device() = default;
    Result<void> create_allocator();
    Result<void> create_bindless();
    Result<void> create_pipeline_objects();
    // Also says that a pipeline comes too late when the game is running.
    Result<VkShaderModule> create_module(std::string_view name, std::span<const uint32_t> code);
    // Records with `record`, submits and waits.
    template <class Record>
    Result<void> run_now(Record&& record);
    Result<BufferHandle> staging(std::span<const std::byte> bytes);
    void destroy_pipeline_objects();
    void save_pipeline_cache();
    void retire(Retired retired);
    void write_texture(uint32_t index, ImageHandle image);
    void release(const Retired& retired);
    void release_everything();
    static VKAPI_ATTR VkBool32 VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                     VkDebugUtilsMessageTypeFlagsEXT types,
                                                     const VkDebugUtilsMessengerCallbackDataEXT* data,
                                                     void* user);

    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkSemaphore timeline_ = VK_NULL_HANDLE;
    uint64_t submitted_ = 0;
    VkPipelineCache pipeline_cache_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout global_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool global_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet global_set_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkSampler shadow_sampler_ = VK_NULL_HANDLE;
    uint32_t textures_ = 0;               // indices given at least once
    std::vector<uint32_t> free_textures_; // of those, the ones to give again
    std::filesystem::path pipeline_cache_path_;
    uint64_t pipeline_cache_hash_ = 0; // of what is on disk
    Pool<Buffer> buffers_;
    Pool<Image> images_;
    std::deque<Retired> retired_; // in the order of `after`
    GpuInfo gpu_;
    std::atomic<uint32_t> validation_errors_ = 0;
    uint32_t queue_family_ = 0;
    VkSampleCountFlags sample_counts_ = VK_SAMPLE_COUNT_1_BIT;
    bool abort_on_validation_error_ = true;
    bool loading_ = true;
};

template <class Handle>
struct ObjectType;

#define NR_RHI_OBJECT_TYPE(Handle, Type)                                                                     \
    template <>                                                                                              \
    struct ObjectType<Handle> {                                                                              \
        static constexpr VkObjectType kValue = Type;                                                         \
    };
NR_RHI_OBJECT_TYPE(VkBuffer, VK_OBJECT_TYPE_BUFFER)
NR_RHI_OBJECT_TYPE(VkImage, VK_OBJECT_TYPE_IMAGE)
NR_RHI_OBJECT_TYPE(VkImageView, VK_OBJECT_TYPE_IMAGE_VIEW)
NR_RHI_OBJECT_TYPE(VkSampler, VK_OBJECT_TYPE_SAMPLER)
NR_RHI_OBJECT_TYPE(VkSemaphore, VK_OBJECT_TYPE_SEMAPHORE)
NR_RHI_OBJECT_TYPE(VkFence, VK_OBJECT_TYPE_FENCE)
NR_RHI_OBJECT_TYPE(VkCommandPool, VK_OBJECT_TYPE_COMMAND_POOL)
NR_RHI_OBJECT_TYPE(VkCommandBuffer, VK_OBJECT_TYPE_COMMAND_BUFFER)
NR_RHI_OBJECT_TYPE(VkPipeline, VK_OBJECT_TYPE_PIPELINE)
NR_RHI_OBJECT_TYPE(VkPipelineCache, VK_OBJECT_TYPE_PIPELINE_CACHE)
NR_RHI_OBJECT_TYPE(VkPipelineLayout, VK_OBJECT_TYPE_PIPELINE_LAYOUT)
NR_RHI_OBJECT_TYPE(VkShaderModule, VK_OBJECT_TYPE_SHADER_MODULE)
NR_RHI_OBJECT_TYPE(VkDescriptorSet, VK_OBJECT_TYPE_DESCRIPTOR_SET)
NR_RHI_OBJECT_TYPE(VkDescriptorSetLayout, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT)
NR_RHI_OBJECT_TYPE(VkDescriptorPool, VK_OBJECT_TYPE_DESCRIPTOR_POOL)
NR_RHI_OBJECT_TYPE(VkSwapchainKHR, VK_OBJECT_TYPE_SWAPCHAIN_KHR)
NR_RHI_OBJECT_TYPE(VkQueryPool, VK_OBJECT_TYPE_QUERY_POOL)
#undef NR_RHI_OBJECT_TYPE

template <class Handle>
void Device::set_name(Handle handle, std::string_view name) const {
    set_name(ObjectType<Handle>::kValue, reinterpret_cast<uint64_t>(handle), name);
}

} // namespace nr::rhi
