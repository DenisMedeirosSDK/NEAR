add_executable(near_headless near_headless/main.cpp)
target_link_libraries(near_headless PRIVATE near_options near::game_sim)
