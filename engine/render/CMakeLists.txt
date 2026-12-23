find_package(Stb REQUIRED)

near_module(render
    SOURCES
        picture.cpp
        renderer.cpp
        stb.cpp
    PUBLIC
        near::core
        near::platform
    PRIVATE
        near::rhi
)
target_include_directories(near_render SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
near_shaders(near_render
    shaders/triangle.slang
)
