find_package(glm CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(xxHash CONFIG REQUIRED)

near_module(core
    SOURCES
        assert.cpp
        error.cpp
        file.cpp
        hash.cpp
        log.cpp
        math.cpp
    PUBLIC
        glm::glm-header-only
    PRIVATE
        spdlog::spdlog
        xxHash::xxhash
        # std::stacktrace lives in a separate library in libstdc++
        $<$<PLATFORM_ID:Linux>:stdc++exp>
)

# GLM settings that change results must be identical in every file, so they travel with the target.
target_compile_definitions(near_core PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RIGHT_HANDED GLM_FORCE_SILENT_WARNINGS)
