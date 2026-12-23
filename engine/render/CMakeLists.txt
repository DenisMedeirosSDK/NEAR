find_package(Stb REQUIRED)

near_module(render
    SOURCES
        frame.cpp
        mesh.cpp
        picture.cpp
        renderer.cpp
        scene.cpp
        stb.cpp
    PUBLIC
        near::core
        near::platform
    PRIVATE
        near::rhi
)
target_include_directories(near_render SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
near_shaders(near_render
    shaders/scene.slang
)
