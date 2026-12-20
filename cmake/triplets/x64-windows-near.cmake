set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CRT_LINKAGE dynamic)
# Every preset uses the release CRT, so one build of each dependency serves them all.
set(VCPKG_BUILD_TYPE release)
# Keep in sync with MSVC_TOOLSET in tools/nearlib/toolchain.py.
set(VCPKG_PLATFORM_TOOLSET_VERSION 14.44)
