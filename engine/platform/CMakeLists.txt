find_package(SDL3 CONFIG REQUIRED)

# SDL's headers stay inside this module: SDL3::SDL3 is PRIVATE, and only platform.cpp includes it.
near_module(platform
    SOURCES
        platform.cpp
    PUBLIC
        near::core
    PRIVATE
        SDL3::SDL3
)
