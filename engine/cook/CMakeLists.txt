find_package(basisu CONFIG REQUIRED)
find_package(fastgltf CONFIG REQUIRED)

near_module(cook
    SOURCES
        cook.cpp
        gltf.cpp
        texture.cpp
    PUBLIC
        near::assets
        near::core
    PRIVATE
        near::data
        basisu::basisu_encoder
        fastgltf::fastgltf
)
