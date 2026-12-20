find_package(doctest CONFIG REQUIRED)

add_executable(near_tests
    main.cpp
    toolchain_test.cpp
)
target_link_libraries(near_tests PRIVATE near_options doctest::doctest)

add_test(NAME near_tests COMMAND near_tests)
