find_package(volk CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)

near_module(rhi
    SOURCES
        bindless.cpp
        commands.cpp
        device.cpp
        frames.cpp
        gpu_timer.cpp
        pipeline.cpp
        resources.cpp
        swapchain.cpp
        upload.cpp
        vma.cpp
    PUBLIC
        near::core
        # Public: rhi's headers expose Vulkan types to engine/render, the other module allowed to use them.
        volk::volk
    PRIVATE
        GPUOpen::VulkanMemoryAllocator
)

# The validation layers built by vcpkg; device.cpp hands this folder to the Vulkan loader. Not in ship.
if(WIN32)
    set(_near_layer_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
else()
    # There the manifest names the library without a folder, for the system's loader path; ours gives the full path.
    set(_near_layer "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib/libVkLayer_khronos_validation.so")
    if(NOT EXISTS "${_near_layer}")
        message(FATAL_ERROR "the validation layer is not in ${_near_layer}; vcpkg.json asks for it")
    endif()
    set(_near_layer_dir "${CMAKE_CURRENT_BINARY_DIR}/layers")
    file(READ "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json"
        _near_manifest)
    string(JSON _near_manifest SET "${_near_manifest}" layer library_path "\"${_near_layer}\"")
    file(WRITE "${_near_layer_dir}/VkLayer_khronos_validation.json" "${_near_manifest}")
endif()
target_compile_definitions(near_rhi PRIVATE "$<$<NOT:$<CONFIG:Release>>:NR_VULKAN_LAYER_DIR=\"${_near_layer_dir}\">")
