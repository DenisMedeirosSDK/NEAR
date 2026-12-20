include("${CMAKE_CURRENT_LIST_DIR}/x64-windows-near.cmake")
# MSVC refuses to link instrumented and plain objects that share std::string or std::vector.
set(VCPKG_C_FLAGS "/fsanitize=address")
set(VCPKG_CXX_FLAGS "/fsanitize=address")
