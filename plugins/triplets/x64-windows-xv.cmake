# Release only, static: each plugin is one file that contains its library
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)
# Visual Studio 2022: what it compiles can also be linked with 2026, but not the other way round
set(VCPKG_PLATFORM_TOOLSET v143)
