find_package(imgui CONFIG REQUIRED)

near_module(render
    SOURCES
        debug_ui.cpp
        frame.cpp
        frame_data.cpp
        lines.cpp
        passes.cpp
        pipelines.cpp
        ranges.cpp
        renderer.cpp
        scene.cpp
        tonemap.cpp
    PUBLIC
        near::assets
        near::core
        near::platform
    PRIVATE
        near::rhi
        imgui::imgui
)
near_shaders(near_render
    shaders/lines.slang
    shaders/scene.slang
    shaders/tonemap.slang
    shaders/ui.slang
)
