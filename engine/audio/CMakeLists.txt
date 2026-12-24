find_package(Threads REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)

# The library is one header, compiled once for whoever uses it.
add_library(near_miniaudio STATIC miniaudio.cpp)
add_library(near::miniaudio ALIAS near_miniaudio)
target_include_directories(near_miniaudio SYSTEM PUBLIC ${MINIAUDIO_INCLUDE_DIR})
target_compile_definitions(near_miniaudio PUBLIC
    MA_NO_ENCODING MA_NO_ENGINE MA_NO_NODE_GRAPH MA_NO_RESOURCE_MANAGER MA_NO_GENERATION)
target_link_libraries(near_miniaudio PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

near_module(audio
    SOURCES
        mixer.cpp
        music.cpp
        output.cpp
        sounds.cpp
    PUBLIC
        near::assets
        near::core
    PRIVATE
        near::miniaudio
)
