# Compile options for code owned by this project. Link to near_options, never set global flags.

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
# /Z7 keeps debug info inside each object: no PDB contention, and ccache can cache it.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")

# lld links much faster than link.exe. Not for ship, whose LTO objects only link.exe understands.
if(WIN32 AND NOT NEAR_SANITIZER AND NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    set(CMAKE_LINKER_TYPE LLD)
endif()

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()

add_library(near_options INTERFACE)

if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # C4127, "conditional expression is constant", fires on legitimate asserts and templates.
    target_compile_options(near_options INTERFACE
        /W4 /WX /wd4127 /permissive- /utf-8 /Zc:__cplusplus /EHsc
        /arch:AVX2 /fp:precise
        $<$<CXX_COMPILER_ID:MSVC>:/Zc:preprocessor>
        # Clang may fuse a*b+c, which changes results; the simulation must not depend on that.
        $<$<CXX_COMPILER_ID:Clang>:/clang:-ffp-contract=off>)
    target_compile_definitions(near_options INTERFACE
        NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(near_options INTERFACE
        -Wall -Wextra -Wshadow -Werror -march=x86-64-v3 -ffp-contract=off)
endif()

if(NEAR_SANITIZER)
    string(TOUPPER "${NEAR_SANITIZER}" _near_sanitizer)
    target_compile_definitions(near_options INTERFACE NR_SANITIZER_${_near_sanitizer}=1)
    if(MSVC)
        target_compile_options(near_options INTERFACE /fsanitize=${NEAR_SANITIZER})
    else()
        target_compile_options(near_options INTERFACE
            -fsanitize=${NEAR_SANITIZER} -fno-omit-frame-pointer -fno-sanitize-recover=all)
        target_link_options(near_options INTERFACE -fsanitize=${NEAR_SANITIZER})
    endif()
endif()

message(STATUS "near: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}, ${CMAKE_BUILD_TYPE}, "
    "sanitizer '${NEAR_SANITIZER}', ${VCPKG_TARGET_TRIPLET}")
