# Included before project(): choices the toolchain needs to know early.

set(NEAR_SANITIZER "" CACHE STRING "address (with undefined on Linux), thread, undefined or empty")
set(NEAR_COMPILER "" CACHE STRING "clang or empty for the platform default")

# Explicit on Windows: with LLVM in PATH, CMake silently prefers clang over MSVC.
if(NOT CMAKE_CXX_COMPILER)
    if(CMAKE_HOST_WIN32)
        if(NEAR_COMPILER STREQUAL "clang")
            set(_near_cc clang-cl)
        else()
            set(_near_cc cl)
        endif()
        set(CMAKE_C_COMPILER ${_near_cc})
        set(CMAKE_CXX_COMPILER ${_near_cc})
    elseif(NEAR_COMPILER STREQUAL "clang" OR NEAR_SANITIZER)
        # Clang has the most complete sanitizers on Linux.
        set(CMAKE_C_COMPILER clang)
        set(CMAKE_CXX_COMPILER clang++)
    endif()
endif()

if(CMAKE_HOST_WIN32)
    set(_near_triplet x64-windows-near)
else()
    set(_near_triplet x64-linux-near)
endif()
set(VCPKG_HOST_TRIPLET ${_near_triplet} CACHE STRING "")
if(NEAR_SANITIZER STREQUAL "address")
    string(APPEND _near_triplet "-asan")
elseif(NEAR_SANITIZER STREQUAL "thread")
    string(APPEND _near_triplet "-tsan")
endif()
set(VCPKG_TARGET_TRIPLET ${_near_triplet} CACHE STRING "")
# Forced, because vcpkg leaves an empty one in the cache of build folders older than the first port.
set(VCPKG_OVERLAY_PORTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ports" CACHE STRING "" FORCE)
set(VCPKG_OVERLAY_TRIPLETS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/triplets" CACHE STRING "")
# One folder per triplet: in manifest mode vcpkg removes whatever does not belong to the current one.
set(VCPKG_INSTALLED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.near/deps/${_near_triplet}" CACHE PATH "")

# Dependencies are built in release only (see the triplets).
set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG Release)
set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release)
