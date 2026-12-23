include("${CMAKE_CURRENT_LIST_DIR}/x64-windows-near.cmake")
# MSVC refuses to link instrumented and plain objects that share std::string or std::vector.
set(VCPKG_C_FLAGS "/fsanitize=address")
set(VCPKG_CXX_FLAGS "/fsanitize=address")

# The Vulkan validation layers are a library the Vulkan loader opens apart from the engine's code, and so are
# the libraries linked into it. They are built without the sanitizer: under ASan their allocator (mimalloc)
# crashes inside vkCreateDevice.
if(PORT MATCHES "^(vulkan-validationlayers|mimalloc|spirv-tools|spirv-cross|spirv-reflect|vulkan-utility-libraries)$")
    set(VCPKG_C_FLAGS "")
    set(VCPKG_CXX_FLAGS "")
endif()
