find_package(volk CONFIG REQUIRED)

near_module(rhi
    SOURCES
        device.cpp
    PUBLIC
        near::core
        # Public: rhi's headers expose Vulkan types to engine/render, the other module allowed to use them.
        volk::volk
)

# The validation layers built by vcpkg; device.cpp hands this folder to the Vulkan loader. Not in ship.
if(WIN32)
    set(_near_layer_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
else()
    set(_near_layer_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/vulkan/explicit_layer.d")
endif()
target_compile_definitions(near_rhi PRIVATE "$<$<NOT:$<CONFIG:Release>>:NR_VULKAN_LAYER_DIR=\"${_near_layer_dir}\">")
