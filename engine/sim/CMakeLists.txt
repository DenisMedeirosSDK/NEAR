find_package(EnTT CONFIG REQUIRED)

near_module(sim
    SOURCES
        component_table.cpp
        input.cpp
        replay.cpp
        rng.cpp
        scene.cpp
        snapshot.cpp
        world.cpp
    PUBLIC
        near::core
        near::data
        EnTT::EnTT
)
