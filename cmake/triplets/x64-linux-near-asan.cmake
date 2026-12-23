include("${CMAKE_CURRENT_LIST_DIR}/x64-linux-near.cmake")
set(VCPKG_C_FLAGS "-fsanitize=address -fno-omit-frame-pointer")
set(VCPKG_CXX_FLAGS "-fsanitize=address -fno-omit-frame-pointer")
# GCC, which builds the dependencies, merges read-only variables with equal contents, and ASan reports the merged
# pair as an ODR violation: SDL has two such tables in one file.
string(APPEND VCPKG_C_FLAGS " -fno-ipa-icf-variables")
string(APPEND VCPKG_CXX_FLAGS " -fno-ipa-icf-variables")

# The Vulkan validation layers are a library the Vulkan loader opens apart from the engine's code, and so are
# the libraries linked into it. They are built without the sanitizer: under ASan their allocator (mimalloc)
# crashes inside vkCreateDevice.
if(PORT MATCHES "^(vulkan-validationlayers|mimalloc|spirv-tools|spirv-cross|spirv-reflect|vulkan-utility-libraries)$")
    set(VCPKG_C_FLAGS "")
    set(VCPKG_CXX_FLAGS "")
endif()
