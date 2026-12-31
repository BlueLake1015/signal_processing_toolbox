#!/bin/bash
# Fetches and builds the libraries behind the plugins, for Linux and Android. Everything goes into deps/,
# nothing is installed on the system. Takes a while the first time.
#   scripts/get_libraries.sh [x64-linux|arm64-android|arm-android|x64-android|x86-android|x64-mingw] [step...]
# Android except arm64 only gets OpenCV, for the sharpening and noise reduction of the core.
# x64-mingw is for the few libraries that Visual Studio cannot compile; for the others on Windows see
# get_libraries.ps1.
# Steps: vcpkg placebo webrtc vmaf magick deepfilter juce faust models (default: what the platform needs). XVSIG_JOBS limits the processors.
set -euo pipefail

vcpkg_commit=9533fbaf585901c1614020b8e7e283b510f6ce3d
root=$(cd "$(dirname "$0")/.." && pwd)
platform=${1:-x64-linux}
shift || true
steps=("$@")
if [ ${#steps[@]} = 0 ]; then
  case $platform in
    x64-linux) steps=(vcpkg placebo webrtc magick deepfilter juce faust models) ;;
    x64-mingw) steps=(vcpkg placebo webrtc vmaf deepfilter models) ;;
    arm-android | x64-android | x86-android) steps=(vcpkg) ;;
    *) steps=(vcpkg models) ;;
  esac
fi
jobs=${XVSIG_JOBS:-$(nproc)}
deps="$root/deps"
prefix="$deps/installed-$platform/$platform-xv"
third="$root/plugins/third_party"
mkdir -p "$deps/downloads" "$prefix" "$deps/models"
cross=()
if [ "$platform" = x64-mingw ]; then # -B: Meson only looks for libraries where the compiler does
  mkdir -p "$deps/build"
  sed "s|^\(c.*\) = \('.*'\)$|\1 = [\2, '-B$prefix/lib/']|" "$root/plugins/triplets/mingw.meson" >"$deps/build/mingw.meson"
  cross=(--cross-file "$deps/build/mingw.meson")
fi

# download <file>: one of scripts/downloads.txt, into deps/downloads
download() {
  local file="$deps/downloads/$1" name for sum address
  read -r name for sum address < <(grep "^$1 " "$root/scripts/downloads.txt")
  if [ ! -f "$file" ] || ! echo "$sum  $file" | sha256sum -c --status; then
    curl -fsSL --retry 3 -o "$file" "$address"
    echo "$sum  $file" | sha256sum -c --status || { echo "$1: wrong checksum" >&2; return 1; }
  fi
}

get_vcpkg() { # most of the libraries, see plugins/vcpkg.json
  if [ ! -d "$deps/vcpkg" ]; then
    git init -q "$deps/vcpkg"
    git -C "$deps/vcpkg" fetch -q --depth 1 https://github.com/microsoft/vcpkg.git $vcpkg_commit
    git -C "$deps/vcpkg" checkout -q FETCH_HEAD
  fi
  [ -x "$deps/vcpkg/vcpkg" ] || "$deps/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
  export ANDROID_NDK_HOME=${ANDROID_NDK_HOME:-$(ls -d "${ANDROID_HOME:-/nowhere}"/ndk/* 2>/dev/null | sort -V | tail -1)}
  local only=()
  case $platform in
    x64-mingw) only=(glslang vulkan-headers) ;; # what the libraries below need
    arm-android | x64-android | x86-android) only=("opencv4[core,intrinsics,thread]") ;;
  esac
  if [ ${#only[@]} -gt 0 ]; then
    (cd "$deps" && VCPKG_DISABLE_METRICS=1 VCPKG_MAX_CONCURRENCY=$jobs "$deps/vcpkg/vcpkg" install --classic --clean-buildtrees-after-build "${only[@]}" \
      --overlay-triplets="$root/plugins/triplets" --triplet "$platform-xv" --host-triplet x64-linux-xv --x-install-root="$deps/installed-$platform")
    return
  fi
  (cd "$root/plugins" && VCPKG_DISABLE_METRICS=1 VCPKG_MAX_CONCURRENCY=$jobs "$deps/vcpkg/vcpkg" install --clean-buildtrees-after-build \
    --overlay-triplets=triplets --triplet "$platform-xv" --host-triplet x64-linux-xv --x-install-root="$deps/installed-$platform")
}

get_placebo() { # needs glslang and Vulkan headers of vcpkg
  git -C "$third/libplacebo" submodule update -q --init --depth 1 3rdparty/glad 3rdparty/jinja 3rdparty/markupsafe 3rdparty/Vulkan-Headers 3rdparty/fast_float
  CPATH="$prefix/include" LIBRARY_PATH="$prefix/lib" meson setup --reconfigure "${cross[@]}" "$deps/build/libplacebo-$platform" "$third/libplacebo" --prefix "$prefix" --libdir lib \
    --buildtype release -Ddefault_library=static -Db_staticpic=true -Dvulkan=enabled -Dvulkan-sdk="$prefix" -Dvk-proc-addr=disabled -Dglslang=enabled -Dshaderc=disabled \
    -Dopengl=disabled -Dlcms=disabled -Dlibdovi=disabled -Ddemos=false -Dunwind=disabled -Dxxhash=disabled \
    -Dcpp_args="-I$prefix/include" -Dcpp_link_args="-L$prefix/lib" -Dc_link_args="-L$prefix/lib"
  CPATH="$prefix/include" LIBRARY_PATH="$prefix/lib" ninja -C "$deps/build/libplacebo-$platform" -j "$jobs" install
}

get_webrtc() {
  mkdir -p "$deps/src" && cp -r "$third/webrtc-audio-processing/." "$deps/src/webrtc" # Meson downloads Abseil into the source
  meson setup --reconfigure "${cross[@]}" "$deps/build/webrtc-$platform" "$deps/src/webrtc" --prefix "$prefix" --libdir lib --buildtype release \
    -Ddefault_library=static -Db_staticpic=true -Dcpp_std=c++17 --wrap-mode=default --force-fallback-for=absl_base,absl_flags,absl_strings,absl_synchronization,absl_optional,abseil-cpp
  ninja -C "$deps/build/webrtc-$platform" -j "$jobs" install
}

get_vmaf() { # on Linux it comes from vcpkg
  checkout vmaf Netflix/vmaf v3.2.1
  meson setup --reconfigure "${cross[@]}" "$deps/build/vmaf-$platform" "$deps/src/vmaf/libvmaf" --prefix "$prefix" --libdir lib --buildtype release -Ddefault_library=static -Denable_tests=false -Denable_docs=false -Dbuilt_in_models=true
  ninja -C "$deps/build/vmaf-$platform" -j "$jobs" install
}

get_magick() {
  download imagemagick.tar.gz
  local build="$deps/build/imagemagick-$platform"
  rm -rf "$build" && mkdir -p "$build"
  tar -xzf "$deps/downloads/imagemagick.tar.gz" -C "$build" --strip-components=1
  (cd "$build" && PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig" ./configure --prefix="$prefix" --disable-shared --enable-static --with-pic --disable-openmp --disable-docs \
    --without-utilities --without-magick-plus-plus --without-perl --without-x --without-modules --without-gvc --without-heic --without-raw --without-openexr \
    --without-fontconfig --without-freetype --without-pango --without-rsvg --without-xml --without-djvu --without-lqr --without-raqm --without-jbig --without-jxl \
    --without-openjp2 --without-dmr --without-uhdr --without-zip --without-zstd --without-bzlib --without-lzma --without-fftw --without-ltdl --without-tcmalloc \
    CPPFLAGS="-I$prefix/include" LDFLAGS="-L$prefix/lib" >/dev/null && make -j "$jobs" >/dev/null && make install >/dev/null)
}

# checkout <folder> <repository> <tag or commit>
checkout() {
  [ -d "$deps/src/$1/.git" ] || git init -q "$deps/src/$1"
  git -C "$deps/src/$1" fetch -q --depth 1 "https://github.com/$2.git" "$3"
  git -C "$deps/src/$1" checkout -q -f FETCH_HEAD
}

get_deepfilter() { # written in Rust, which is only installed inside deps/
  # Not a newer version: those use native thread local variables on Windows, for which GNU ld makes wrong
  # relocations, so that the plugin crashes
  local rust=1.88.0
  export RUSTUP_HOME="$deps/rust/rustup" CARGO_HOME="$deps/rust/cargo"
  if [ ! -x "$CARGO_HOME/bin/cargo" ]; then
    curl -fsSL -o "$deps/downloads/rustup-init" https://static.rust-lang.org/rustup/dist/x86_64-unknown-linux-gnu/rustup-init
    (cd "$deps/downloads" && curl -fsSL https://static.rust-lang.org/rustup/dist/x86_64-unknown-linux-gnu/rustup-init.sha256 | sed 's|[^ ]*$|rustup-init|' | sha256sum -c --status)
    chmod +x "$deps/downloads/rustup-init"
    "$deps/downloads/rustup-init" -y -q --no-modify-path --profile minimal --default-toolchain none
  fi
  "$CARGO_HOME/bin/rustup" -q toolchain install $rust --profile minimal --no-self-update
  checkout deepfilter Rikorose/DeepFilterNet 7b14b895fe7fc42cab72b4a4c1e49c982bd6404b
  local target=() output=release
  if [ "$platform" = x64-mingw ]; then
    "$CARGO_HOME/bin/rustup" -q target add --toolchain $rust x86_64-pc-windows-gnu
    target=(--target x86_64-pc-windows-gnu) output=x86_64-pc-windows-gnu/release
  fi
  "$CARGO_HOME/bin/cargo" +$rust build --release -q -j "$jobs" "${target[@]}" --manifest-path "$deps/src/deepfilter/Cargo.toml" -p deep_filter --no-default-features --features capi --lib --target-dir "$deps/build/deepfilter-$rust"
  cp "$deps/build/deepfilter-$rust/$output/libdf.a" "$prefix/lib/"
  cp "$deps/src/deepfilter/models/DeepFilterNet3_onnx.tar.gz" "$deps/models/"
}

get_juce() { # is compiled with its plugin
  checkout juce juce-framework/JUCE 9.0.7
}

get_faust() { # the compiler as a library, with its interpreter
  checkout faust grame-cncm/faust 2.95.5
  git -C "$deps/src/faust" submodule update -q --init --depth 1 libraries
  cmake -S "$deps/src/faust/build" -B "$deps/build/faust-$platform" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -C "$deps/src/faust/build/backends/interp.cmake" -DINCLUDE_STATIC=ON -DINCLUDE_DYNAMIC=OFF -DINCLUDE_EXECUTABLE=OFF -DINCLUDE_OSC=OFF -DINCLUDE_HTTP=OFF >/dev/null
  cmake --build "$deps/build/faust-$platform" -j "$jobs" >/dev/null
  find "$deps/build/faust-$platform" "$deps/src/faust/build/lib" -name libfaust.a -exec cp {} "$prefix/lib/" \;
}

get_models() { # neural networks and shaders, for all platforms
  download rnnoise.tar.gz
  mkdir -p "$deps/rnnoise" && tar -xzf "$deps/downloads/rnnoise.tar.gz" -C "$deps/rnnoise"
  download realesrgan.zip
  python3 -I -c 'import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
for n in z.namelist():
    if n.startswith("models/realesr"):
        open(sys.argv[2] + "/" + n.split("/")[-1], "wb").write(z.read(n))' "$deps/downloads/realesrgan.zip" "$deps/models"
  for file in rife-v4.6.bin rife-v4.6.param gtcrn.onnx Anime4K_Upscale_CNN_x2_M.glsl Anime4K_Restore_CNN_M.glsl NVScaler.glsl NVSharpen.glsl FSR.glsl; do
    download $file
    cp "$deps/downloads/$file" "$deps/models/"
  done
  cp "$third/tonemapping/PBR_Neutral/pbrNeutral.cube" "$third/znedi3/nnedi3_weights.bin" "$deps/models/"
  cp -r "$third/hdr-toys/shaders/hdr-toys" "$deps/models/"
  # ONNX Runtime: the official binaries
  local runtime="$deps/onnxruntime-$platform"
  case $platform in
    x64-linux) download onnxruntime.tgz
      mkdir -p "$runtime" && tar -xzf "$deps/downloads/onnxruntime.tgz" -C "$runtime" --strip-components=1 ;;
    arm64-android) download onnxruntime.aar
      mkdir -p "$runtime/lib" && unzip -qo "$deps/downloads/onnxruntime.aar" 'headers/*' 'jni/arm64-v8a/libonnxruntime.so' -d "$runtime"
      rm -rf "$runtime/include" && mv "$runtime/headers" "$runtime/include" && mv "$runtime/jni/arm64-v8a/libonnxruntime.so" "$runtime/lib/" ;;
  esac
}

git -C "$third/znedi3" submodule update -q --init --depth 1 graphengine
for step in "${steps[@]}"; do
  echo "== $step"
  "get_$step"
done
