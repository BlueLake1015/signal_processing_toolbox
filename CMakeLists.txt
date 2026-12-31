cmake_minimum_required(VERSION 3.21)

# The plugins use the libraries that scripts/get_libraries.* puts into deps/
option(XVSIG_BUILD_PLUGINS "Build the plugins for further libraries, if these are in deps/" ON)
set(XVSIG_VCPKG "${CMAKE_CURRENT_SOURCE_DIR}/deps/vcpkg/scripts/buildsystems/vcpkg.cmake")
if(XVSIG_BUILD_PLUGINS AND EXISTS "${XVSIG_VCPKG}" AND NOT DEFINED PROJECT_NAME)
  if(ANDROID_ABI STREQUAL "arm64-v8a")
    set(_platform arm64-android)
  elseif(ANDROID_ABI STREQUAL "armeabi-v7a")
    set(_platform arm-android)
  elseif(ANDROID_ABI STREQUAL "x86_64")
    set(_platform x64-android)
  elseif(ANDROID_ABI)
    set(_platform "${ANDROID_ABI}-android")
  elseif(CMAKE_TOOLCHAIN_FILE MATCHES "mingw")
    set(_platform x64-mingw)
  elseif(CMAKE_HOST_WIN32)
    set(_platform x64-windows)
  else()
    set(_platform x64-linux)
  endif()
  set(VCPKG_TARGET_TRIPLET "${_platform}-xv" CACHE STRING "")
  set(VCPKG_INSTALLED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/installed-${_platform}" CACHE PATH "")
  set(VCPKG_OVERLAY_TRIPLETS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/triplets" CACHE STRING "")
  set(VCPKG_MANIFEST_MODE OFF CACHE BOOL "")
  if(EXISTS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}" AND NOT CMAKE_TOOLCHAIN_FILE STREQUAL XVSIG_VCPKG)
    if(CMAKE_TOOLCHAIN_FILE)
      set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" CACHE FILEPATH "")
    endif()
    set(CMAKE_TOOLCHAIN_FILE "${XVSIG_VCPKG}" CACHE FILEPATH "" FORCE)
  endif()
endif()

project(XvSignal VERSION 2.1.0 LANGUAGES C CXX DESCRIPTION "Signal processing for video, images and audio")

option(XVSIG_SHARED "Build a shared library (off: static, for use with add_subdirectory)" ON)
option(XVSIG_BUILD_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})
option(XVSIG_BUILD_TOOLS "Build XvSignalTool, a converter and benchmark for the command line" ${PROJECT_IS_TOP_LEVEL})
option(XVSIG_BUILD_EXAMPLES "Build the examples" ${PROJECT_IS_TOP_LEVEL})

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
  # The C interface passes no objects of the runtime, so XvSignal.dll can contain its own. It then
  # works in every program, without the Visual C++ Redistributable.
  if(NOT CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
endif()

if(MSVC)
  add_compile_options(/MP) # several files at the same time
endif()

include(GNUInstallDirs)
find_package(Threads REQUIRED)
add_subdirectory(third_party EXCLUDE_FROM_ALL)

if(XVSIG_SHARED)
  add_library(XvSignal SHARED)
else()
  add_library(XvSignal STATIC)
  target_compile_definitions(XvSignal PUBLIC XVSIG_STATIC)
endif()
add_library(Xv::XvSignal ALIAS XvSignal)

set(XVSIG_HEADERS
  include/XvSignal/XvSigAudio.h
  include/XvSignal/XvSigCommon.h
  include/XvSignal/XvSigFilter.h
  include/XvSignal/XvSigImage.h
  include/XvSignal/XvSigPlugin.h
  include/XvSignal/XvSigPlugin.hpp
  include/XvSignal/XvSigVideo.h
  include/XvSignal/XvSignal.h
  include/XvSignal/XvSignal.hpp)
target_sources(XvSignal PRIVATE
  ${XVSIG_HEADERS}
  src/audio/Converter.cpp
  src/audio/Eq.cpp
  src/audio/Limiter.cpp
  src/audio/Loudness.cpp
  src/audio/Stretch.cpp
  src/audio/Voice.cpp
  src/common/AlignedBuffer.h
  src/common/Common.cpp
  src/common/Error.h
  src/common/ThreadPool.cpp
  src/common/ThreadPool.h
  src/filter/Builtin.cpp
  src/filter/Filter.cpp
  src/filter/Registry.cpp
  src/filter/Registry.h
  src/image/Blend.cpp
  src/image/Icc.cpp
  src/image/Rotate.cpp
  src/video/Color.cpp
  src/video/Color.h
  src/video/ColorMap.cpp
  src/video/ColorMap.h
  src/video/Compare.cpp
  src/video/FastPath.cpp
  src/video/FastPath.h
  src/video/Format.cpp
  src/video/Format.h
  src/video/Kernels.cpp
  src/video/Kernels.h
  src/video/Lut3D.cpp
  src/video/Lut3D.h
  src/video/Planes.h
  src/video/RowAccess.cpp
  src/video/RowAccess.h
  src/video/ToneMap.cpp
  src/video/ToneMap.h
  src/video/Video.cpp
  src/video/ZimgPass.cpp
  src/video/ZimgPass.h)
target_include_directories(XvSignal
  PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>" "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
  PRIVATE src)
target_compile_definitions(XvSignal PRIVATE XVSIG_BUILD "XVSIG_VERSION=\"${PROJECT_VERSION}\"")
target_link_libraries(XvSignal PRIVATE xvsig_third_party Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
  set_target_properties(XvSignal PROPERTIES PREFIX "") # XvSignal.dll with every compiler
elseif(NOT ANDROID)
  set_target_properties(XvSignal PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
endif()

if(MSVC)
  target_compile_options(XvSignal PRIVATE /W4 /utf-8 /permissive- /bigobj /wd4324) # 4324: alignment as intended
  target_compile_definitions(XvSignal PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
  if(XVSIG_SHARED) # the version in the properties of the file
    configure_file(cmake/XvSignal.rc.in cmake/XvSignal.rc @ONLY)
    target_sources(XvSignal PRIVATE "${PROJECT_BINARY_DIR}/cmake/XvSignal.rc")
  endif()
else()
  target_compile_options(XvSignal PRIVATE -Wall -Wextra)
  if(XVSIG_SHARED AND MINGW)
    target_link_options(XvSignal PRIVATE -static) # no libstdc++ or winpthread DLLs
  elseif(XVSIG_SHARED AND NOT APPLE)
    # Other copies of zimg, libyuv or Speex in the same program must not get mixed up with ours
    target_link_options(XvSignal PRIVATE "-Wl,--version-script=${PROJECT_SOURCE_DIR}/cmake/XvSignal.map" -Wl,--no-undefined -Wl,--gc-sections)
    set_property(TARGET XvSignal APPEND PROPERTY LINK_DEPENDS "${PROJECT_SOURCE_DIR}/cmake/XvSignal.map")
  endif()
endif()

if(XVSIG_BUILD_PLUGINS AND XVSIG_SHARED)
  add_subdirectory(plugins)
  get_property(_plugins GLOBAL PROPERTY XVSIG_PLUGINS)
  if(_plugins)
    list(TRANSFORM _plugins REPLACE "(.+)" "\"\\1\"")
    list(JOIN _plugins "," _plugins)
    target_compile_definitions(XvSignal PRIVATE "XVSIG_PLUGIN_NAMES=${_plugins}")
  endif()
endif()

if(ANDROID) # programs find the library next to them after "adb push"
  add_link_options("-Wl,-rpath,$ORIGIN")
endif()
if(XVSIG_BUILD_TOOLS)
  add_subdirectory(tools)
endif()
if(XVSIG_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
if(XVSIG_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# ---- installation ----
if(XVSIG_SHARED)
  include(CMakePackageConfigHelpers)
  set(XVSIG_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/XvSignal")
  install(TARGETS XvSignal EXPORT XvSignalTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
  if(XVSIG_BUILD_TOOLS)
    install(TARGETS XvSignalTool RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  endif()
  install(FILES ${XVSIG_HEADERS} DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/XvSignal")
  install(FILES THIRD_PARTY_LICENSES.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")
  install(EXPORT XvSignalTargets NAMESPACE Xv:: DESTINATION "${XVSIG_CMAKE_DIR}")
  write_basic_package_version_file("${PROJECT_BINARY_DIR}/cmake/XvSignalConfigVersion.cmake" COMPATIBILITY SameMajorVersion)
  install(FILES cmake/XvSignalConfig.cmake "${PROJECT_BINARY_DIR}/cmake/XvSignalConfigVersion.cmake" DESTINATION "${XVSIG_CMAKE_DIR}")
endif()
