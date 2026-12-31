# Builds the upstream libraries, which are unmodified git submodules, as static libraries that end
# up inside XvSignal. Their own build systems are not used: they differ too much (autotools, Meson,
# old CMake versions) and none of them covers GCC, Visual Studio and the Android NDK alike.

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/zimg/src")
  message(FATAL_ERROR "The submodules are missing. Run: git submodule update --init --depth 1")
endif()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_EXTENSIONS ON) # the inline assembly of libyuv

# Warnings in foreign code are not ours to fix
if(MSVC)
  add_compile_options(/W0)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES)
else()
  add_compile_options(-w)
endif()

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _cpu)
if(MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
  string(TOLOWER "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" _cpu)
endif()
set(XVSIG_X86 OFF)
set(XVSIG_ARM64 OFF)
set(XVSIG_ARM32 OFF)
if(_cpu MATCHES "^(x86_64|amd64|x64|i[3-6]86|x86)$")
  set(XVSIG_X86 ON)
elseif(_cpu MATCHES "^(aarch64|arm64)$")
  set(XVSIG_ARM64 ON)
elseif(_cpu MATCHES "^arm")
  set(XVSIG_ARM32 ON)
endif()

# ---- zimg: scaling, colour spaces, bit depth and dither ------------------
set(_zimg "${CMAKE_CURRENT_SOURCE_DIR}/zimg/src/zimg")
file(GLOB _zimg_common "${_zimg}/api/*.cpp" "${_zimg}/colorspace/*.cpp" "${_zimg}/common/*.cpp" "${_zimg}/depth/*.cpp"
     "${_zimg}/graph/*.cpp" "${_zimg}/resize/*.cpp" "${_zimg}/unresize/*.cpp")
add_library(xvsig_zimg STATIC ${_zimg_common})
target_compile_features(xvsig_zimg PRIVATE cxx_std_14)
target_include_directories(xvsig_zimg PRIVATE "${_zimg}" INTERFACE "${_zimg}/api")
if(NOT MSVC)
  target_compile_options(xvsig_zimg PRIVATE -fno-fast-math -ffp-contract=off)
endif()

function(xvsig_simd suffix gnu_flags msvc_flags)
  file(GLOB files "${_zimg}/*/x86/*_${suffix}.cpp")
  target_sources(xvsig_zimg PRIVATE ${files})
  if(MSVC)
    set_source_files_properties(${files} PROPERTIES COMPILE_OPTIONS "${msvc_flags}")
  else()
    set_source_files_properties(${files} PROPERTIES COMPILE_OPTIONS "${gnu_flags}")
  endif()
endfunction()

if(XVSIG_X86)
  target_compile_definitions(xvsig_zimg PRIVATE ZIMG_X86 ZIMG_X86_AVX512)
  set(_avx512 -mavx512f -mavx512cd -mavx512vl -mavx512bw -mavx512dq)
  file(GLOB _zimg_x86 "${_zimg}/*/x86/*_x86.cpp" "${_zimg}/common/x86/x86util.cpp")
  target_sources(xvsig_zimg PRIVATE ${_zimg_x86})
  xvsig_simd(sse "-msse" "")
  xvsig_simd(sse2 "-msse2" "")
  xvsig_simd(avx "-mavx" "/arch:AVX")
  xvsig_simd(ivb "-mavx;-mf16c" "/arch:AVX")
  xvsig_simd(avx2 "-mavx2;-mf16c;-mfma" "/arch:AVX2")
  xvsig_simd(avx512 "${_avx512}" "/arch:AVX512")
  xvsig_simd(avx512_vnni "${_avx512};-mavx512vnni" "/arch:AVX512")
elseif(XVSIG_ARM64 OR XVSIG_ARM32)
  target_compile_definitions(xvsig_zimg PRIVATE ZIMG_ARM)
  file(GLOB _zimg_arm "${_zimg}/*/arm/*.cpp")
  target_sources(xvsig_zimg PRIVATE ${_zimg_arm})
  if(XVSIG_ARM32)
    file(GLOB _zimg_neon "${_zimg}/*/arm/*_neon.cpp" "${_zimg}/common/arm/neon_util.cpp")
    set_source_files_properties(${_zimg_neon} PROPERTIES COMPILE_OPTIONS "-march=armv7-a;-mfpu=neon-vfpv4")
  endif()
endif()

# ---- libyuv: rotation, blending and the fast 8 bit conversions -----------
set(_yuv "${CMAKE_CURRENT_SOURCE_DIR}/libyuv")
file(GLOB _yuv_sources "${_yuv}/source/*.cc")
list(FILTER _yuv_sources EXCLUDE REGEX "(neon|neon64|sve|sme)\\.cc$")
add_library(xvsig_yuv STATIC ${_yuv_sources})
target_compile_features(xvsig_yuv PRIVATE cxx_std_17)
target_include_directories(xvsig_yuv PUBLIC "${_yuv}/include")
if(XVSIG_ARM64 AND NOT MSVC)
  file(GLOB _yuv_neon "${_yuv}/source/*_neon64.cc")
  target_sources(xvsig_yuv PRIVATE ${_yuv_neon})
  set_source_files_properties(${_yuv_neon} PROPERTIES COMPILE_OPTIONS "-march=armv8.2-a+dotprod+i8mm")
  target_compile_definitions(xvsig_yuv PRIVATE LIBYUV_DISABLE_SVE LIBYUV_DISABLE_SME)
elseif(XVSIG_ARM32)
  file(GLOB _yuv_neon "${_yuv}/source/*_neon.cc")
  target_sources(xvsig_yuv PRIVATE ${_yuv_neon})
  target_compile_definitions(xvsig_yuv PRIVATE LIBYUV_NEON=1)
endif()

# ---- Highway: reads and writes interleaved pixels --------------------------
set(_hwy "${CMAKE_CURRENT_SOURCE_DIR}/highway")
add_library(xvsig_hwy STATIC "${_hwy}/hwy/abort.cc" "${_hwy}/hwy/aligned_allocator.cc" "${_hwy}/hwy/per_target.cc"
                             "${_hwy}/hwy/targets.cc")
target_compile_features(xvsig_hwy PUBLIC cxx_std_17)
target_include_directories(xvsig_hwy SYSTEM PUBLIC "${_hwy}")
# SSE4, AVX2, AVX-512 and NEON cover the field; more variants would only make the library bigger
target_compile_definitions(xvsig_hwy PUBLIC HWY_STATIC_DEFINE
  "HWY_DISABLED_TARGETS=(HWY_ALL_SVE|HWY_SSSE3|HWY_AVX3_DL|HWY_AVX3_ZEN4|HWY_AVX3_SPR|HWY_AVX10_2|HWY_NEON_BF16)")
if(XVSIG_ARM32)
  target_compile_options(xvsig_hwy PUBLIC -march=armv7-a -mfpu=neon-vfpv4)
endif()

# ---- Little CMS: ICC profiles --------------------------------------------
file(GLOB _lcms_sources "${CMAKE_CURRENT_SOURCE_DIR}/lcms2/src/*.c")
add_library(xvsig_lcms2 STATIC ${_lcms_sources})
target_include_directories(xvsig_lcms2 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/lcms2/include"
                                       PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/lcms2/src")
target_compile_definitions(xvsig_lcms2 PUBLIC CMS_NO_REGISTER_KEYWORD)

# ---- libplacebo: tone curves and gamut mapping ---------------------------
# Only its colour mathematics, which runs on the processor. The plugin contains the renderer for the GPU.
# config/placebo contains what its own build system would generate, for the version of the submodule.
set(_placebo "${PROJECT_SOURCE_DIR}/plugins/third_party/libplacebo/src")
add_library(xvsig_placebo STATIC "${_placebo}/colorspace.c" "${_placebo}/common.c" "${_placebo}/gamut_mapping.c" "${_placebo}/tone_mapping.c")
target_compile_definitions(xvsig_placebo PUBLIC PL_STATIC)
target_include_directories(xvsig_placebo SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/config/placebo" "${_placebo}/include" PRIVATE "${_placebo}")
if(MSVC)
  target_compile_options(xvsig_placebo PRIVATE /std:c11 /experimental:c11atomics /utf-8 "/FI${CMAKE_CURRENT_SOURCE_DIR}/config/placebo/msvc.h")
else()
  target_compile_definitions(xvsig_placebo PRIVATE _GNU_SOURCE)
endif()

# ---- libsamplerate: sample rate conversion -------------------------------
set(_src "${CMAKE_CURRENT_SOURCE_DIR}/libsamplerate")
add_library(xvsig_samplerate STATIC "${_src}/src/samplerate.c" "${_src}/src/src_linear.c" "${_src}/src/src_sinc.c" "${_src}/src/src_zoh.c")
target_compile_definitions(xvsig_samplerate PRIVATE HAVE_CONFIG_H)
target_include_directories(xvsig_samplerate PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/config/samplerate" PUBLIC "${_src}/include")

# ---- SpeexDSP: noise suppression, gain control, echo cancellation --------
set(_speex "${CMAKE_CURRENT_SOURCE_DIR}/speexdsp")
add_library(xvsig_speexdsp STATIC
  "${_speex}/libspeexdsp/fftwrap.c" "${_speex}/libspeexdsp/filterbank.c" "${_speex}/libspeexdsp/mdf.c"
  "${_speex}/libspeexdsp/preprocess.c" "${_speex}/libspeexdsp/smallft.c")
target_compile_definitions(xvsig_speexdsp PRIVATE FLOATING_POINT USE_SMALLFT EXPORT=)
if(MSVC)
  target_compile_definitions(xvsig_speexdsp PRIVATE inline=__inline)
else()
  target_compile_definitions(xvsig_speexdsp PRIVATE VAR_ARRAYS)
endif()
target_include_directories(xvsig_speexdsp PUBLIC "${_speex}/include" "${CMAKE_CURRENT_SOURCE_DIR}/config/speex")

# ---- libebur128: loudness ------------------------------------------------
set(_ebur "${CMAKE_CURRENT_SOURCE_DIR}/libebur128/ebur128")
add_library(xvsig_ebur128 STATIC "${_ebur}/ebur128.c")
target_include_directories(xvsig_ebur128 PUBLIC "${_ebur}" PRIVATE "${_ebur}/queue")

# ---- pffft: Fourier transform --------------------------------------------
set(_pffft "${CMAKE_CURRENT_SOURCE_DIR}/pffft")
add_library(xvsig_pffft STATIC "${_pffft}/src/pffft.c" "${_pffft}/src/pffft_common.c")
target_include_directories(xvsig_pffft PUBLIC "${_pffft}/include" PRIVATE "${_pffft}/src" "${_pffft}/include/pffft")
target_compile_definitions(xvsig_pffft PUBLIC PFFFT_STATIC_DEFINE PRIVATE PFFFT_SCALVEC_ENABLED=1)

# ---- Signalsmith Stretch: speed and pitch (header only) ------------------
add_library(xvsig_stretch INTERFACE)
target_include_directories(xvsig_stretch SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/signalsmith-stretch/include"
                                                          "${CMAKE_CURRENT_SOURCE_DIR}/signalsmith-linear/include")

# ---- Signalsmith DSP: filters and envelopes (header only) ----------------
add_library(xvsig_dsp INTERFACE)
target_include_directories(xvsig_dsp SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/signalsmith-dsp/include")

add_library(xvsig_third_party INTERFACE)
target_link_libraries(xvsig_third_party INTERFACE xvsig_zimg xvsig_yuv xvsig_hwy xvsig_lcms2 xvsig_placebo xvsig_samplerate
                                                  xvsig_speexdsp xvsig_ebur128 xvsig_pffft xvsig_stretch xvsig_dsp)
