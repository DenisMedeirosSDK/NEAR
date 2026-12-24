find_package(Stb REQUIRED)
find_package(fastgltf CONFIG REQUIRED)

near_module(assets
    SOURCES
        gltf.cpp
        mesh.cpp
        picture.cpp
        stb.cpp
    PUBLIC
        near::core
    PRIVATE
        fastgltf::fastgltf
)
target_include_directories(near_assets SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
