add_executable(near_headless near_headless/main.cpp near_headless/network.cpp)
target_link_libraries(near_headless PRIVATE near_options near::assets near::game_config near::game_input near::game_net near::game_sim)

add_executable(near_cooker near_cooker/main.cpp)
target_link_libraries(near_cooker PRIVATE near_options near::cook)

add_executable(near_game near_game/main.cpp)
target_link_libraries(near_game PRIVATE near_options near::game_flow near::game_input near::game_net near::game_present near::platform)

add_executable(near_shot near_shot/main.cpp)
target_link_libraries(near_shot PRIVATE near_options near::game_present near::ui)

add_executable(near_listen near_listen/main.cpp)
target_link_libraries(near_listen PRIVATE near_options near::game_present)

add_executable(near_bench near_bench/main.cpp)
target_link_libraries(near_bench PRIVATE near_options near::game_present)

add_executable(near_editor near_editor/main.cpp)
target_link_libraries(near_editor PRIVATE near_options near::editor near::platform)
