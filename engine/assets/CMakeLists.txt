find_package(Stb REQUIRED)

near_module(assets
    SOURCES
        cooked.cpp
        effect.cpp
        material.cpp
        mesh.cpp
        picture.cpp
        quality.cpp
        skeleton.cpp
        sound.cpp
        stb.cpp
    PUBLIC
        near::core
        near::data
)
target_include_directories(near_assets SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
