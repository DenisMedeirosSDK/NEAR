cmake_minimum_required(VERSION 3.28)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(NearPlatform)

project(near LANGUAGES C CXX)

include(NearOptions)
include(NearModule)
include(NearShaders)
enable_testing()

add_subdirectory(engine/core)
add_subdirectory(engine/data)
add_subdirectory(engine/assets)
add_subdirectory(engine/sim)
add_subdirectory(engine/physics)
add_subdirectory(engine/input)
add_subdirectory(engine/platform)
add_subdirectory(engine/rhi)
add_subdirectory(engine/render)
add_subdirectory(game)
add_subdirectory(apps)
add_subdirectory(tests)
