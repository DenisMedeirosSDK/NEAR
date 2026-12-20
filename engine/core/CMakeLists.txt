find_package(spdlog CONFIG REQUIRED)

near_module(core
    SOURCES
        assert.cpp
        error.cpp
        log.cpp
    PRIVATE
        spdlog::spdlog
        # std::stacktrace lives in a separate library in libstdc++
        $<$<PLATFORM_ID:Linux>:stdc++exp>
)
