find_package(fastgltf CONFIG REQUIRED)

near_module(cook
    SOURCES
        cook.cpp
        gltf.cpp
    PUBLIC
        near::assets
        near::core
    PRIVATE
        near::data
        fastgltf::fastgltf
)
