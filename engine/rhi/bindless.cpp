// The part of Device with the one descriptor set of the engine: every texture in an array, indexed by
// materials. Buffers need no descriptors, since shaders read them by address.

#include "core/assert.h"
#include "core/error.h"
#include "rhi/commands.h"
#include "rhi/device.h"

#include <algorithm>
#include <array>

namespace nr::rhi {

namespace {

constexpr uint32_t kMaxTextures = 4096;
constexpr uint32_t kTexturesBinding = 0;
constexpr uint32_t kSamplerBinding = 1;
// Images with several samples are of another type in shaders, so they have an array of their own, with the
// same indices.
constexpr uint32_t kMultisampledBinding = 2;
// Compares with a depth instead of reading it, for shadows.
constexpr uint32_t kShadowSamplerBinding = 3;

} // namespace

VkSampleCountFlagBits nearest_samples(VkSampleCountFlags supported, uint32_t wanted) {
    VkSampleCountFlagBits best = VK_SAMPLE_COUNT_1_BIT;
    for (const VkSampleCountFlagBits count :
         {VK_SAMPLE_COUNT_1_BIT, VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_8_BIT}) {
        if ((supported & count) != 0) {
            best = count;
            if (static_cast<uint32_t>(count) >= wanted) {
                break;
            }
        }
    }
    return best;
}

Result<void> Device::create_bindless() {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical_device_, &properties);
    sample_counts_ =
        properties.limits.framebufferColorSampleCounts & properties.limits.framebufferDepthSampleCounts &
        properties.limits.sampledImageColorSampleCounts & properties.limits.sampledImageDepthSampleCounts;
    const VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                      .magFilter = VK_FILTER_LINEAR,
                                      .minFilter = VK_FILTER_LINEAR,
                                      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
                                      .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                      .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                      .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                      .anisotropyEnable = VK_TRUE,
                                      .maxAnisotropy = std::min(8.f, properties.limits.maxSamplerAnisotropy),
                                      .maxLod = VK_LOD_CLAMP_NONE};
    if (const VkResult result = vkCreateSampler(device_, &sampler, nullptr, &sampler_);
        result != VK_SUCCESS) {
        return fail("cannot create the texture sampler: {}", to_string(result));
    }
    set_name(sampler_, "sampler_repeat");
    const VkSamplerCreateInfo shadow{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                     .magFilter = VK_FILTER_LINEAR,
                                     .minFilter = VK_FILTER_LINEAR,
                                     .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                     .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                     .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                     .compareEnable = VK_TRUE,
                                     // Reverse-Z: lit when not farther than what the light saw.
                                     .compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL};
    if (const VkResult result = vkCreateSampler(device_, &shadow, nullptr, &shadow_sampler_);
        result != VK_SUCCESS) {
        return fail("cannot create the shadow sampler: {}", to_string(result));
    }
    set_name(shadow_sampler_, "sampler_shadow");

    const std::array bindings{VkDescriptorSetLayoutBinding{.binding = kTexturesBinding,
                                                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                                           .descriptorCount = kMaxTextures,
                                                           .stageFlags = VK_SHADER_STAGE_ALL},
                              VkDescriptorSetLayoutBinding{.binding = kSamplerBinding,
                                                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
                                                           .descriptorCount = 1,
                                                           .stageFlags = VK_SHADER_STAGE_ALL,
                                                           .pImmutableSamplers = &sampler_},
                              VkDescriptorSetLayoutBinding{.binding = kMultisampledBinding,
                                                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                                           .descriptorCount = kMaxTextures,
                                                           .stageFlags = VK_SHADER_STAGE_ALL},
                              VkDescriptorSetLayoutBinding{.binding = kShadowSamplerBinding,
                                                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
                                                           .descriptorCount = 1,
                                                           .stageFlags = VK_SHADER_STAGE_ALL,
                                                           .pImmutableSamplers = &shadow_sampler_}};
    // Most of the array is empty, and an index is written while frames in flight read others.
    constexpr VkDescriptorBindingFlags kArray = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                                VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                                                VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
    const std::array<VkDescriptorBindingFlags, 4> flags{kArray, 0, kArray, 0};
    const VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(flags.size()),
        .pBindingFlags = flags.data()};
    const VkDescriptorSetLayoutCreateInfo layout{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &flags_info,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT,
        .bindingCount = static_cast<uint32_t>(bindings.size()),
        .pBindings = bindings.data()};
    if (const VkResult result = vkCreateDescriptorSetLayout(device_, &layout, nullptr, &global_layout_);
        result != VK_SUCCESS) {
        return fail("cannot create the layout of the texture array: {}", to_string(result));
    }
    set_name(global_layout_, "global_set_layout");

    const std::array sizes{
        VkDescriptorPoolSize{.type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .descriptorCount = 2 * kMaxTextures},
        VkDescriptorPoolSize{.type = VK_DESCRIPTOR_TYPE_SAMPLER, .descriptorCount = 2}};
    const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                          .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
                                          .maxSets = 1,
                                          .poolSizeCount = static_cast<uint32_t>(sizes.size()),
                                          .pPoolSizes = sizes.data()};
    if (const VkResult result = vkCreateDescriptorPool(device_, &pool, nullptr, &global_pool_);
        result != VK_SUCCESS) {
        return fail("cannot create the descriptor pool: {}", to_string(result));
    }
    set_name(global_pool_, "global_pool");
    const VkDescriptorSetAllocateInfo set{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                          .descriptorPool = global_pool_,
                                          .descriptorSetCount = 1,
                                          .pSetLayouts = &global_layout_};
    if (const VkResult result = vkAllocateDescriptorSets(device_, &set, &global_set_); result != VK_SUCCESS) {
        return fail("cannot allocate the texture array: {}", to_string(result));
    }
    set_name(global_set_, "global_set");
    return {};
}

Result<uint32_t> Device::bind_texture(ImageHandle image) {
    if (free_textures_.empty() && textures_ == kMaxTextures) {
        return fail("the engine holds {} textures and all are taken", kMaxTextures);
    }
    uint32_t index = textures_;
    if (free_textures_.empty()) {
        ++textures_;
    } else {
        index = free_textures_.back();
        free_textures_.pop_back();
    }
    write_texture(index, image);
    return index;
}

void Device::rebind_texture(uint32_t index, ImageHandle image) {
    NR_ASSERT(index < textures_, "texture {} of {} was never bound", index, textures_);
    wait_idle();
    write_texture(index, image);
}

void Device::write_texture(uint32_t index, ImageHandle image) {
    const VkDescriptorImageInfo info{.imageView = get(image).view, .imageLayout = use::kSampled.layout};
    const VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = global_set_,
        .dstBinding = get(image).samples == VK_SAMPLE_COUNT_1_BIT ? kTexturesBinding : kMultisampledBinding,
        .dstArrayElement = index,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        .pImageInfo = &info};
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void Device::unbind_texture(uint32_t index) {
    NR_ASSERT(index < textures_, "texture {} of {} was never bound", index, textures_);
    retire({.type = VK_OBJECT_TYPE_SAMPLER, .object = index});
}

void Device::bind_globals(VkCommandBuffer commands) const {
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &global_set_,
                            0, nullptr);
}

} // namespace nr::rhi
