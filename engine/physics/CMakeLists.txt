find_package(Jolt CONFIG REQUIRED)

# Jolt's headers stay inside this module: Jolt::Jolt is PRIVATE, and only .cpp files and jolt.h include it.
near_module(physics
    SOURCES
        components.cpp
        jolt_jobs.cpp
        physics.cpp
    PUBLIC
        near::core
        near::data
        near::sim
    PRIVATE
        Jolt::Jolt
)
