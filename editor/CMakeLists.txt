# The editor without its window: what it opens, changes, shows and saves. The game includes nothing of it.
find_package(imgui CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)
add_library(near_editor_core STATIC
    document.cpp
    editor.cpp
    gizmo.cpp
    inspector.cpp
    play.cpp
    viewport.cpp
)
add_library(near::editor ALIAS near_editor_core)
target_include_directories(near_editor_core PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_editor_core PUBLIC near::game_present PRIVATE near_options imgui::imgui imguizmo::imguizmo)
