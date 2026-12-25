find_package(doctest CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)

add_executable(near_tests
    main.cpp
    toolchain_test.cpp
    assets/picture_test.cpp
    audio/mixer_test.cpp
    audio/music_test.cpp
    cook/animation_test.cpp
    cook/cook_test.cpp
    cook/gltf_test.cpp
    cook/sound_test.cpp
    cook/texture_test.cpp
    core/error_test.cpp
    core/file_test.cpp
    core/id_hash_test.cpp
    core/jobs_test.cpp
    assets/material_test.cpp
    assets/quality_test.cpp
    core/log_test.cpp
    core/math_test.cpp
    core/memory_test.cpp
    core/sanitizer_test.cpp
    core/time_test.cpp
    data/json_test.cpp
    data/serialize_test.cpp
    game/changes_test.cpp
    game/character_test.cpp
    game/door_test.cpp
    game/effects_test.cpp
    game/animation_test.cpp
    game/extract_test.cpp
    game/flow_test.cpp
    game/hud_test.cpp
    game/match_test.cpp
    game/players_test.cpp
    game/report_test.cpp
    game/sounds_test.cpp
    game/split_screen_test.cpp
    input/devices_test.cpp
    nav/nav_test.cpp
    net/commands_test.cpp
    net/connection_test.cpp
    net/discovery_test.cpp
    net/online_test.cpp
    editor/document_test.cpp
    editor/editor_test.cpp
    editor/play_test.cpp
    editor/viewport_test.cpp
    net/playback_test.cpp
    net/prediction_test.cpp
    net/transport_test.cpp
    net/world_state_test.cpp
    physics/physics_test.cpp
    platform/typing_test.cpp
    platform/window_test.cpp
    render/clusters_test.cpp
    render/frame_test.cpp
    render/furnace_test.cpp
    render/image_test.cpp
    render/particles_test.cpp
    render/passes_test.cpp
    render/ranges_test.cpp
    render/reload_test.cpp
    render/renderer_test.cpp
    render/shadows_test.cpp
    render/skin_test.cpp
    render/sun_test.cpp
    rhi/device_test.cpp
    rhi/frames_test.cpp
    sim/events_test.cpp
    sim/fsm_test.cpp
    sim/replay_test.cpp
    sim/scene_test.cpp
    sim/snapshot_test.cpp
    sim/world_test.cpp
    ui/problems_test.cpp
    ui/ui_test.cpp
    support/cooked.cpp
    support/death.cpp
    support/gpu.cpp
    support/machine.cpp
    support/reference.cpp
    support/temp_dir.cpp
)
target_include_directories(near_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(near_tests PRIVATE NEAR_SOURCE_DIR="${PROJECT_SOURCE_DIR}" NEAR_GAME="$<TARGET_FILE:near_game>")
add_dependencies(near_tests near_game)
target_link_libraries(near_tests PRIVATE near_options near::assets near::audio near::cook near::core near::data near::editor near::game_config near::game_flow near::game_sim near::game_input near::game_net near::game_present near::input near::net near::platform near::render near::rhi near::ui doctest::doctest imgui::imgui)

near_shaders(near_tests
    render/every_light.slang
    render/furnace.slang
)

add_test(NAME near_tests COMMAND near_tests)
