# Game rules: what the simulation does. Knows nothing about screens or sound (docs/ARQUITETURA.md, section 2.2).
add_library(near_game_sim STATIC
    sim/schema.cpp
    sim/tick.cpp
)
add_library(near::game_sim ALIAS near_game_sim)
target_include_directories(near_game_sim PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(near_game_sim PUBLIC near::sim near::physics PRIVATE near_options)
