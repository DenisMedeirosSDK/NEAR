include("${CMAKE_CURRENT_LIST_DIR}/x64-linux-near.cmake")
set(VCPKG_C_FLAGS "-fsanitize=thread -fno-omit-frame-pointer")
set(VCPKG_CXX_FLAGS "-fsanitize=thread -fno-omit-frame-pointer")
# Without instrumentation here, TSan cannot see the synchronization inside libraries and reports false races.
