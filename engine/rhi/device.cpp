#include "rhi/device.h"

#include "core/assert.h"
#include "core/log.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <format>
#include <optional>
#include <ranges>

namespace nr::rhi {

namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";
constexpr uint32_t kRequiredApi = VK_API_VERSION_1_3;

std::string version_string(uint32_t version) {
    return std::format("{}.{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version),
                       VK_API_VERSION_PATCH(version));
}

std::string lowercase(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

void set_environment(const char* name, const std::string& value);

#ifdef NR_VULKAN_LAYER_DIR
// The validation layers built by vcpkg are not registered with the system: the loader finds them through
// VK_ADD_LAYER_PATH, which keeps any folder the user already listed there.
void add_layer_path() {
    std::string value = NR_VULKAN_LAYER_DIR;
    if (value.empty()) {
        return;
    }
#ifdef _WIN32
    constexpr char kSeparator = ';';
#else
    constexpr char kSeparator = ':';
#endif
    if (const char* current = std::getenv("VK_ADD_LAYER_PATH"); current != nullptr && *current != '\0') {
        const std::string existing = current;
        if (existing.find(value) != std::string::npos) {
            return;
        }
        value = existing + kSeparator + value;
    }
    set_environment("VK_ADD_LAYER_PATH", value);
}
#endif

void set_environment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

// Implicit layers are installed by other programs (overlays of RivaTuner, Steam, Epic...) and load into every
// Vulkan process. They would draw over `near shot` images and change timings, so the engine runs without them
// unless the user's environment already says otherwise.
void disable_implicit_layers() {
    const char* current = std::getenv("VK_LOADER_LAYERS_DISABLE");
    if (current == nullptr || *current == '\0') {
        set_environment("VK_LOADER_LAYERS_DISABLE", "~implicit~");
    }
}

bool has_layer(const char* name) {
    uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> layers(count);
    vkEnumerateInstanceLayerProperties(&count, layers.data());
    return std::ranges::any_of(
        layers, [&](const VkLayerProperties& layer) { return std::string_view(layer.layerName) == name; });
}

std::vector<std::string> instance_extensions(const char* layer) {
    uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(layer, &count, nullptr);
    std::vector<VkExtensionProperties> properties(count);
    vkEnumerateInstanceExtensionProperties(layer, &count, properties.data());
    std::vector<std::string> names;
    names.reserve(count);
    for (const VkExtensionProperties& property : properties) {
        names.emplace_back(property.extensionName);
    }
    return names;
}

bool contains(const std::vector<std::string>& names, std::string_view name) {
    return std::ranges::find(names, name) != names.end();
}

const char* type_name(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return "discrete";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return "integrated";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return "virtual";
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return "cpu";
    default:
        return "other";
    }
}

int type_rank(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return 4;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return 3;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return 1;
    default:
        return 0;
    }
}

// The feature structures chained the way vkGetPhysicalDeviceFeatures2 and vkCreateDevice want them.
struct FeatureChain {
    VkPhysicalDeviceFeatures2 core{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceVulkan11Features v11{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features v12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features v13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};

    FeatureChain() { link(); }

    FeatureChain(const FeatureChain&) = delete;
    FeatureChain& operator=(const FeatureChain&) = delete;

    void link() {
        core.pNext = &v11;
        v11.pNext = &v12;
        v12.pNext = &v13;
        v13.pNext = nullptr;
    }
};

// The features the engine turns on: exactly those FeatureSupport checks.
void enable_required(FeatureChain& chain) {
    chain.core.features.samplerAnisotropy = VK_TRUE;
    chain.core.features.textureCompressionBC = VK_TRUE;
    chain.core.features.multiDrawIndirect = VK_TRUE;
    chain.core.features.drawIndirectFirstInstance = VK_TRUE;
    chain.v11.shaderDrawParameters = VK_TRUE;
    chain.v12.timelineSemaphore = VK_TRUE;
    chain.v12.bufferDeviceAddress = VK_TRUE;
    chain.v12.descriptorIndexing = VK_TRUE;
    chain.v12.runtimeDescriptorArray = VK_TRUE;
    chain.v12.descriptorBindingPartiallyBound = VK_TRUE;
    chain.v12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    chain.v12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    chain.v12.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
    chain.v12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
    chain.v12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    chain.v12.drawIndirectCount = VK_TRUE;
    chain.v13.dynamicRendering = VK_TRUE;
    chain.v13.synchronization2 = VK_TRUE;
    chain.v13.maintenance4 = VK_TRUE;
}

struct Candidate {
    VkPhysicalDevice device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    std::vector<std::string> missing;
    std::optional<uint32_t> queue_family;
};

Candidate inspect(VkPhysicalDevice device, bool presentation) {
    Candidate candidate{.device = device};
    vkGetPhysicalDeviceProperties(device, &candidate.properties);

    FeatureSupport support{.api_version = candidate.properties.apiVersion};
    uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
    support.swapchain = std::ranges::any_of(extensions, [](const VkExtensionProperties& e) {
        return std::string_view(e.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    });

    if (candidate.properties.apiVersion >= kRequiredApi) {
        FeatureChain chain;
        vkGetPhysicalDeviceFeatures2(device, &chain.core);
        support.sampler_anisotropy = chain.core.features.samplerAnisotropy != 0;
        support.texture_compression_bc = chain.core.features.textureCompressionBC != 0;
        support.multi_draw_indirect = chain.core.features.multiDrawIndirect != 0;
        support.draw_indirect_first_instance = chain.core.features.drawIndirectFirstInstance != 0;
        support.shader_draw_parameters = chain.v11.shaderDrawParameters != 0;
        support.timeline_semaphore = chain.v12.timelineSemaphore != 0;
        support.buffer_device_address = chain.v12.bufferDeviceAddress != 0;
        support.descriptor_indexing = chain.v12.descriptorIndexing != 0;
        support.runtime_descriptor_array = chain.v12.runtimeDescriptorArray != 0;
        support.partially_bound = chain.v12.descriptorBindingPartiallyBound != 0;
        support.variable_descriptor_count = chain.v12.descriptorBindingVariableDescriptorCount != 0;
        support.update_after_bind_sampled_image = chain.v12.descriptorBindingSampledImageUpdateAfterBind != 0;
        support.update_after_bind_storage_buffer =
            chain.v12.descriptorBindingStorageBufferUpdateAfterBind != 0;
        support.update_unused_while_pending = chain.v12.descriptorBindingUpdateUnusedWhilePending != 0;
        support.nonuniform_sampled_image_indexing = chain.v12.shaderSampledImageArrayNonUniformIndexing != 0;
        support.draw_indirect_count = chain.v12.drawIndirectCount != 0;
        support.dynamic_rendering = chain.v13.dynamicRendering != 0;
        support.synchronization2 = chain.v13.synchronization2 != 0;
        support.maintenance4 = chain.v13.maintenance4 != 0;
    }
    candidate.missing = missing_features(support, presentation);

    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
    constexpr VkQueueFlags kNeeded = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    for (uint32_t i = 0; i < count; ++i) {
        if ((families[i].queueFlags & kNeeded) == kNeeded) {
            candidate.queue_family = i;
            break;
        }
    }
    if (!candidate.queue_family) {
        candidate.missing.emplace_back("a queue family with graphics and compute");
    }
    return candidate;
}

} // namespace

std::string_view to_string(VkResult result) {
    switch (result) {
    case VK_SUCCESS:
        return "VK_SUCCESS";
    case VK_NOT_READY:
        return "VK_NOT_READY";
    case VK_TIMEOUT:
        return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR:
        return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY:
        return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED:
        return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST:
        return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_LAYER_NOT_PRESENT:
        return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT:
        return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT:
        return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER:
        return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR:
        return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR:
        return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR:
        return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
    default:
        return "VkResult (unnamed)";
    }
}

std::vector<std::string> missing_features(const FeatureSupport& support, bool presentation) {
    std::vector<std::string> missing;
    if (support.api_version < kRequiredApi) {
        missing.push_back(
            std::format("Vulkan 1.3 (the driver offers {})", version_string(support.api_version)));
        return missing; // the feature structures below do not exist before 1.3
    }
    const std::array<std::pair<bool, const char*>, 20> checks{{
        {support.dynamic_rendering, "dynamicRendering"},
        {support.synchronization2, "synchronization2"},
        {support.maintenance4, "maintenance4"},
        {support.timeline_semaphore, "timelineSemaphore"},
        {support.buffer_device_address, "bufferDeviceAddress"},
        {support.descriptor_indexing, "descriptorIndexing"},
        {support.runtime_descriptor_array, "runtimeDescriptorArray"},
        {support.partially_bound, "descriptorBindingPartiallyBound"},
        {support.variable_descriptor_count, "descriptorBindingVariableDescriptorCount"},
        {support.update_after_bind_sampled_image, "descriptorBindingSampledImageUpdateAfterBind"},
        {support.update_after_bind_storage_buffer, "descriptorBindingStorageBufferUpdateAfterBind"},
        {support.update_unused_while_pending, "descriptorBindingUpdateUnusedWhilePending"},
        {support.nonuniform_sampled_image_indexing, "shaderSampledImageArrayNonUniformIndexing"},
        {support.draw_indirect_count, "drawIndirectCount"},
        {support.multi_draw_indirect, "multiDrawIndirect"},
        {support.draw_indirect_first_instance, "drawIndirectFirstInstance"},
        {support.sampler_anisotropy, "samplerAnisotropy"},
        {support.texture_compression_bc, "textureCompressionBC"},
        {support.shader_draw_parameters, "shaderDrawParameters"},
        {support.swapchain || !presentation, VK_KHR_SWAPCHAIN_EXTENSION_NAME},
    }};
    for (const auto& [present, name] : checks) {
        if (!present) {
            missing.emplace_back(name);
        }
    }
    return missing;
}

Result<std::unique_ptr<Device>> Device::create(const DeviceDesc& desc) {
    disable_implicit_layers();
    if (volkInitialize() != VK_SUCCESS) {
        return fail(
            "Vulkan is not available: no Vulkan driver was found (vulkan-1.dll on Windows, libvulkan.so.1 "
            "on Linux). Install or update the GPU driver; without a GPU, Mesa's lavapipe renders on the CPU");
    }
    const uint32_t loader_version = volkGetInstanceVersion();
    if (loader_version < kRequiredApi) {
        return fail("the Vulkan loader offers version {}, and the engine needs 1.3; update the GPU driver",
                    version_string(loader_version));
    }

    std::vector<const char*> layers;
    std::vector<std::string> wanted = desc.instance_extensions;
    if (desc.validation) {
#ifdef NR_VULKAN_LAYER_DIR
        add_layer_path();
#endif
        if (!has_layer(kValidationLayer)) {
            return fail(
                "the validation layer {} was not found; it is built by vcpkg (vulkan-validationlayers): "
                "run python tools/near.py build. To start without it, turn DeviceDesc::validation off",
                kValidationLayer);
        }
        layers.push_back(kValidationLayer);
        wanted.emplace_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    const std::vector<std::string> available = instance_extensions(nullptr);
    const std::vector<std::string> from_layer =
        desc.validation ? instance_extensions(kValidationLayer) : std::vector<std::string>{};
    const bool layer_settings = contains(from_layer, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
    if (layer_settings) {
        wanted.emplace_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
    }
    std::vector<const char*> extensions;
    for (const std::string& name : wanted) {
        if (!contains(available, name) && !contains(from_layer, name)) {
            return fail("the Vulkan instance extension {} is not available; update the GPU driver", name);
        }
        extensions.push_back(name.c_str());
    }

    std::unique_ptr<Device> device(new Device());
    device->abort_on_validation_error_ = desc.abort_on_validation_error;
    device->pipeline_cache_path_ = desc.pipeline_cache;

    const VkApplicationInfo app{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                .pApplicationName = "NEAR",
                                .applicationVersion = 1,
                                .pEngineName = "NEAR",
                                .engineVersion = 1,
                                .apiVersion = kRequiredApi};
    const VkDebugUtilsMessengerCreateInfoEXT messenger_info{
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
        .pfnUserCallback = &Device::on_message,
        .pUserData = device.get()};
    // Synchronization validation finds missing barriers, the hardest Vulkan bugs to see.
    const VkBool32 enabled = VK_TRUE;
    const VkLayerSettingEXT setting{.pLayerName = kValidationLayer,
                                    .pSettingName = "validate_sync",
                                    .type = VK_LAYER_SETTING_TYPE_BOOL32_EXT,
                                    .valueCount = 1,
                                    .pValues = &enabled};
    const VkLayerSettingsCreateInfoEXT settings{.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT,
                                                .pNext = &messenger_info,
                                                .settingCount = 1,
                                                .pSettings = &setting};
    const void* chain = nullptr;
    if (desc.validation) {
        chain =
            layer_settings ? static_cast<const void*>(&settings) : static_cast<const void*>(&messenger_info);
    }
    const VkInstanceCreateInfo instance_info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                             .pNext = chain,
                                             .pApplicationInfo = &app,
                                             .enabledLayerCount = static_cast<uint32_t>(layers.size()),
                                             .ppEnabledLayerNames = layers.data(),
                                             .enabledExtensionCount =
                                                 static_cast<uint32_t>(extensions.size()),
                                             .ppEnabledExtensionNames = extensions.data()};
    if (const VkResult result = vkCreateInstance(&instance_info, nullptr, &device->instance_);
        result != VK_SUCCESS) {
        return fail("vkCreateInstance failed with {}", to_string(result));
    }
    volkLoadInstanceOnly(device->instance_);
    if (desc.validation && vkCreateDebugUtilsMessengerEXT(device->instance_, &messenger_info, nullptr,
                                                          &device->messenger_) != VK_SUCCESS) {
        return fail("cannot receive the validation layers' messages (vkCreateDebugUtilsMessengerEXT failed)");
    }

    uint32_t count = 0;
    vkEnumeratePhysicalDevices(device->instance_, &count, nullptr);
    std::vector<VkPhysicalDevice> physical(count);
    vkEnumeratePhysicalDevices(device->instance_, &count, physical.data());
    if (count == 0) {
        return fail(
            "the Vulkan driver lists no GPU; update the GPU driver, or install Mesa's lavapipe to render on "
            "the CPU");
    }
    std::vector<Candidate> candidates;
    candidates.reserve(count);
    for (VkPhysicalDevice handle : physical) {
        candidates.push_back(inspect(handle, desc.presentation));
    }
    const std::string filter = lowercase(desc.gpu);
    const Candidate* chosen = nullptr;
    for (const Candidate& candidate : candidates) {
        const bool named =
            filter.empty() || lowercase(candidate.properties.deviceName).find(filter) != std::string::npos;
        if (!named || !candidate.missing.empty()) {
            continue;
        }
        if (chosen == nullptr ||
            type_rank(candidate.properties.deviceType) > type_rank(chosen->properties.deviceType)) {
            chosen = &candidate;
        }
    }
    if (chosen == nullptr) {
        std::string report;
        for (const Candidate& candidate : candidates) {
            report += std::format("\n  {} ({}): ", candidate.properties.deviceName,
                                  type_name(candidate.properties.deviceType));
            if (!filter.empty() &&
                lowercase(candidate.properties.deviceName).find(filter) == std::string::npos) {
                report += std::format("name does not contain '{}'", desc.gpu);
            } else {
                report += "missing ";
                for (size_t i = 0; i < candidate.missing.size(); ++i) {
                    report += (i == 0 ? "" : ", ") + candidate.missing[i];
                }
            }
        }
        return fail("no GPU has the features the engine needs (docs/ARQUITETURA.md, section 8):{}", report);
    }

    device->physical_device_ = chosen->device;
    device->queue_family_ = *chosen->queue_family;
    VkPhysicalDeviceDriverProperties driver{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
                                           .pNext = &driver};
    vkGetPhysicalDeviceProperties2(chosen->device, &properties);
    device->gpu_ = {.name = chosen->properties.deviceName,
                    .type = type_name(chosen->properties.deviceType),
                    .driver = std::format("{} {}", driver.driverName, driver.driverInfo),
                    .api_version = chosen->properties.apiVersion};

    FeatureChain features;
    enable_required(features);
    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo queue_info{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                             .queueFamilyIndex = device->queue_family_,
                                             .queueCount = 1,
                                             .pQueuePriorities = &priority};
    std::vector<const char*> device_extensions;
    if (desc.presentation) {
        device_extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }
    const VkDeviceCreateInfo device_info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                                         .pNext = &features.core,
                                         .queueCreateInfoCount = 1,
                                         .pQueueCreateInfos = &queue_info,
                                         .enabledExtensionCount =
                                             static_cast<uint32_t>(device_extensions.size()),
                                         .ppEnabledExtensionNames = device_extensions.data()};
    if (const VkResult result =
            vkCreateDevice(device->physical_device_, &device_info, nullptr, &device->device_);
        result != VK_SUCCESS) {
        return fail("vkCreateDevice failed on {} with {}", device->gpu_.name, to_string(result));
    }
    volkLoadDevice(device->device_);
    vkGetDeviceQueue(device->device_, device->queue_family_, 0, &device->queue_);
    device->set_name(VK_OBJECT_TYPE_QUEUE, reinterpret_cast<uint64_t>(device->queue_), "main_queue");
    if (Result<void> ready = device->create_allocator(); !ready) {
        return std::unexpected(std::move(ready).error());
    }
    if (Result<void> ready = device->create_bindless(); !ready) {
        return std::unexpected(std::move(ready).error());
    }
    if (Result<void> ready = device->create_pipeline_objects(); !ready) {
        return std::unexpected(std::move(ready).error());
    }
    log::info("rhi", "{} ({}), Vulkan {}, {}{}", device->gpu_.name, device->gpu_.type,
              version_string(device->gpu_.api_version), device->gpu_.driver,
              desc.validation ? ", validation on" : "");
    return device;
}

Device::~Device() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        destroy_pipeline_objects();
        release_everything();
        vkDestroyDevice(device_, nullptr);
    }
    if (messenger_ != VK_NULL_HANDLE) {
        vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
    }
}

void Device::set_name(VkObjectType type, uint64_t handle, std::string_view name) const {
    if (messenger_ == VK_NULL_HANDLE || handle == 0) {
        return; // the extension is only enabled with validation
    }
    const std::string text(name);
    const VkDebugUtilsObjectNameInfoEXT info{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
                                             .objectType = type,
                                             .objectHandle = handle,
                                             .pObjectName = text.c_str()};
    vkSetDebugUtilsObjectNameEXT(device_, &info);
}

void Device::begin_label(VkCommandBuffer commands, const char* name) const {
    if (messenger_ != VK_NULL_HANDLE) {
        const VkDebugUtilsLabelEXT label{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT,
                                         .pLabelName = name};
        vkCmdBeginDebugUtilsLabelEXT(commands, &label);
    }
}

void Device::end_label(VkCommandBuffer commands) const {
    if (messenger_ != VK_NULL_HANDLE) {
        vkCmdEndDebugUtilsLabelEXT(commands);
    }
}

VKAPI_ATTR VkBool32 VKAPI_CALL Device::on_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                  VkDebugUtilsMessageTypeFlagsEXT types,
                                                  const VkDebugUtilsMessengerCallbackDataEXT* data,
                                                  void* user) {
    const std::string_view message = data->pMessage != nullptr ? data->pMessage : "";
    // General messages come from the loader, about the machine rather than the engine: a broken layer that
    // another program registered, for example. Only the validation layers' errors are bugs.
    const bool validation = (types & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) != 0;
    const bool error = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
    if (!validation) {
        if (error) {
            log::warn("vulkan", "{}", message);
        } else {
            log::debug("vulkan", "{}", message);
        }
        return VK_FALSE;
    }
    if (!error) {
        log::warn("vulkan", "{}", message);
        return VK_FALSE;
    }
    auto* device = static_cast<Device*>(user);
    device->validation_errors_.fetch_add(1);
    log::error("vulkan", "{}", message);
    if (device->abort_on_validation_error_) {
        assert_failed("no Vulkan validation error", std::string(message));
    }
    return VK_FALSE;
}

} // namespace nr::rhi
