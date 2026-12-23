add_executable(near_headless near_headless/main.cpp)
target_link_libraries(near_headless PRIVATE near_options near::game_sim)

add_executable(near_game near_game/main.cpp)
target_link_libraries(near_game PRIVATE near_options near::game_sim near::platform near::render)
