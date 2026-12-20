set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CRT_LINKAGE dynamic)
# Every preset uses the release CRT, so one build of each dependency serves them all.
set(VCPKG_BUILD_TYPE release)
# Keep in sync with MSVC_TOOLSET in tools/nearlib/toolchain.py.
set(VCPKG_PLATFORM_TOOLSET_VERSION 14.44)

# Tracy stays silent until the app asks for it (nr::profiler::start): no socket and no thread in tests, so no firewall
# prompt on Windows. Only localhost, and no broadcast to the local network.
if(PORT STREQUAL "tracy")
    set(VCPKG_CMAKE_CONFIGURE_OPTIONS
        -DTRACY_ON_DEMAND=ON -DTRACY_ONLY_LOCALHOST=ON -DTRACY_NO_BROADCAST=ON
        -DTRACY_MANUAL_LIFETIME=ON -DTRACY_DELAYED_INIT=ON)
endif()
