find_package(EnTT CONFIG REQUIRED)

near_module(sim
    SOURCES
        assets.cpp
        component_table.cpp
        components.cpp
        events.cpp
        input.cpp
        recorder.cpp
        replay.cpp
        rng.cpp
        scene.cpp
        snapshot.cpp
        wire.cpp
        world.cpp
    PUBLIC
        near::core
        near::data
        EnTT::EnTT
)
