find_package(SDL3 CONFIG REQUIRED)

# SDL's headers stay inside this module: SDL3::SDL3 is PRIVATE, and only its .cpp files include it.
near_module(platform
    SOURCES
        platform.cpp
        program.cpp
        virtual_gamepad.cpp
        virtual_keyboard.cpp
    PUBLIC
        near::core
        near::input
    PRIVATE
        SDL3::SDL3
)
