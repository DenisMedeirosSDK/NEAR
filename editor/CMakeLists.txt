# The editor without its window: what it opens, changes, undoes and saves. The game includes nothing of it.
add_library(near_editor_core STATIC
    document.cpp
)
add_library(near::editor ALIAS near_editor_core)
target_include_directories(near_editor_core PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_editor_core PUBLIC near::sim PRIVATE near_options)
