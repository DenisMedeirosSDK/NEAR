# Game rules: what the simulation does. Knows nothing about screens or sound (docs/ARQUITETURA.md, section 2.2).
add_library(near_game_sim STATIC
    sim/components.cpp
    sim/bot.cpp
    sim/doors.cpp
    sim/match.cpp
    sim/players.cpp
    sim/schema.cpp
    sim/tick.cpp
)
add_library(near::game_sim ALIAS near_game_sim)
target_include_directories(near_game_sim PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_game_sim PUBLIC near::sim near::physics near::nav PRIVATE near_options)

# What a game over the network needs to know of its rules.
add_library(near_game_net STATIC
    net/online.cpp
    net/prediction.cpp
)
add_library(near::game_net ALIAS near_game_net)
target_include_directories(near_game_net PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_game_net PUBLIC near::game_sim near::net PRIVATE near_options)

# How local devices become commands. Apart from presentation, so that near_headless can check the control file.
add_library(near_game_input STATIC
    input/controls.cpp
    input/menu.cpp
    input/players.cpp
)
add_library(near::game_input ALIAS near_game_input)
target_include_directories(near_game_input PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_game_input PUBLIC near::game_sim near::input PRIVATE near_options)

# Configuration files of the game's own. Apart from presentation, so that near_headless can check them.
add_library(near_game_config STATIC
    config/effects.cpp
    config/settings.cpp
    config/sounds.cpp
)
add_library(near::game_config ALIAS near_game_config)
target_include_directories(near_game_config PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_game_config PUBLIC near::data PRIVATE near_options)

# The screens of the program, from the title to the result. Knows no window, so tests go through all of them.
add_library(near_game_flow STATIC
    flow/flow.cpp
)
add_library(near::game_flow ALIAS near_game_flow)
target_include_directories(near_game_flow PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_game_flow PUBLIC near::game_config near::game_input near::game_sim PRIVATE near_options)

# What the player sees and hears: reads the simulation and never writes to it.
find_package(imgui CONFIG REQUIRED)
add_library(near_game_present STATIC
    present/animation.cpp
    present/camera.cpp
    present/changes.cpp
    present/debug.cpp
    present/effects.cpp
    present/extract.cpp
    present/hud.cpp
    present/report.cpp
    present/sounds.cpp
)
add_library(near::game_present ALIAS near_game_present)
target_include_directories(near_game_present PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_game_present PUBLIC near::assets near::audio near::game_config near::game_sim near::render near::ui PRIVATE near_options imgui::imgui)
