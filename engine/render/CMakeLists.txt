find_package(imgui CONFIG REQUIRED)

near_module(render
    SOURCES
        debug_ui.cpp
        frame.cpp
        frame_data.cpp
        lines.cpp
        renderer.cpp
        scene.cpp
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
    shaders/ui.slang
)
