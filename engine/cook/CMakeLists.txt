find_package(basisu CONFIG REQUIRED)
find_package(fastgltf CONFIG REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)

near_module(cook
    SOURCES
        cook.cpp
        gltf.cpp
        mesh.cpp
        texture.cpp
    PUBLIC
        near::assets
        near::core
    PRIVATE
        near::data
        basisu::basisu_encoder
        fastgltf::fastgltf
        meshoptimizer::meshoptimizer
)
