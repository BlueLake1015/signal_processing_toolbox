#!/bin/bash
# Builds XvSignal for Android and packs it as an AAR with Prefab, which Gradle offers to CMake as a package.
#   scripts/build_android.sh [abi...]        default: arm64-v8a armeabi-v7a x86_64 x86
# Set ANDROID_NDK_HOME, or ANDROID_HOME to use the newest NDK in it. XVSIG_MIN_SDK: default 24.
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
abis=("$@")
[ ${#abis[@]} -gt 0 ] || abis=(arm64-v8a armeabi-v7a x86_64 x86)
ndk=${ANDROID_NDK_HOME:-$(ls -d "${ANDROID_HOME:-/nowhere}"/ndk/* 2>/dev/null | sort -V | tail -1)}
[ -f "$ndk/build/cmake/android.toolchain.cmake" ] || { echo "The Android NDK was not found: set ANDROID_NDK_HOME" >&2; exit 1; }
api=${XVSIG_MIN_SDK:-24}
version=$(sed -n 's/^project(XvSignal VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
ndk_major=$(sed -n 's/^Pkg.Revision *= *\([0-9]*\).*/\1/p' "$ndk/source.properties")

mkdir -p "$root/build-android"
pids=()
for abi in "${abis[@]}"; do
  (
    build="$root/build-android/$abi"
    # The C interface passes no C++ objects, so the C++ library can be inside
    cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI="$abi" -DANDROID_PLATFORM="android-$api" -DANDROID_STL=c++_static -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON >"$build.log" 2>&1 &&
    cmake --build "$build" -j "${XVSIG_JOBS:-6}" >>"$build.log" 2>&1 &&
    cmake --install "$build" --strip --prefix "$root/dist/android/$abi" >>"$build.log" 2>&1 ||
    { echo "$abi: FAILED, see $build.log" >&2; grep -E "error|undefined" "$build.log" | head -20 >&2; exit 1; }
    echo "$abi: $(find "$root/dist/android/$abi/lib" -name "libxvsig_*.so" | wc -l) plugins, XvSignal $(stat -c %s "$root/dist/android/$abi/lib/libXvSignal.so") bytes"
  ) &
  pids+=($!)
done
for pid in "${pids[@]}"; do wait "$pid" || exit 1; done

pack() { # pack <folder> <aar>
python3 -I - "$1" "$2" <<'PYTHON'
import io, os, sys, zipfile
package, aar = sys.argv[1:]
empty = io.BytesIO()
zipfile.ZipFile(empty, "w").close() # an AAR needs a classes.jar, even without classes
with zipfile.ZipFile(aar, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("classes.jar", empty.getvalue())
    z.writestr("R.txt", "")
    for folder, _, files in sorted(os.walk(package)):
        for name in sorted(files):
            path = os.path.join(folder, name)
            z.write(path, os.path.relpath(path, package))
PYTHON
}

package="$root/build-android/aar"
rm -rf "$package"
module="$package/prefab/modules/XvSignal"
mkdir -p "$module/include"
cp -r "$root/include/XvSignal" "$module/include/"
echo "{\"schema_version\": 2, \"name\": \"XvSignal\", \"version\": \"$version\", \"dependencies\": []}" >"$package/prefab/prefab.json"
echo '{"export_libraries": [], "library_name": "libXvSignal"}' >"$module/module.json"
for abi in "${abis[@]}"; do
  mkdir -p "$module/libs/android.$abi"
  cp "$root/dist/android/$abi/lib/libXvSignal.so" "$module/libs/android.$abi/"
  echo "{\"abi\": \"$abi\", \"api\": $api, \"ndk\": $ndk_major, \"stl\": \"none\", \"static\": false}" >"$module/libs/android.$abi/abi.json"
done
cat >"$package/AndroidManifest.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="xv.signal">
    <uses-sdk android:minSdkVersion="$api" />
</manifest>
XML
mkdir -p "$package/META-INF"
cp "$root/THIRD_PARTY_LICENSES.md" "$package/META-INF/"
aar="$root/dist/android/XvSignal-$version.aar"
pack "$package" "$aar"
echo "$aar"

# The licences of all libraries behind the plugins
mkdir -p "$root/dist/android/licenses"
for abi in "${abis[@]}"; do
  [ ! -d "$root/dist/android/$abi/share/doc/XvSignal/licenses" ] || cp -r "$root/dist/android/$abi/share/doc/XvSignal/licenses/." "$root/dist/android/licenses/"
done

# One AAR for each plugin, so that an app only contains what it uses. Their data is in the assets.
declare -A data=([ncnn]="realesr-animevideov3-x*.* rife-v4.6.*" [onnxruntime]="gtcrn.onnx")
declare -A extra=([onnxruntime]="libonnxruntime.so")
for file in $(find "$root/dist/android" -name 'libxvsig_*.so' -printf '%f\n' | sort -u); do
  name=${file#libxvsig_} && name=${name%.so}
  package="$root/build-android/aar-$name"
  rm -rf "$package"
  for abi in "${abis[@]}"; do
    [ -f "$root/dist/android/$abi/lib/$file" ] || continue
    mkdir -p "$package/jni/$abi"
    for library in "$file" ${extra[$name]:-}; do cp "$root/dist/android/$abi/lib/$library" "$package/jni/$abi/"; done
  done
  [ -d "$package" ] || continue # built earlier, for other ABIs
  for pattern in ${data[$name]:-}; do
    mkdir -p "$package/assets/xvsignal"
    cp "$root"/deps/models/$pattern "$package/assets/xvsignal/"
  done
  cat >"$package/AndroidManifest.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="xv.signal.$name">
    <uses-sdk android:minSdkVersion="$api" />
</manifest>
XML
  pack "$package" "$root/dist/android/XvSignal-$name-$version.aar"
done
ls "$root/dist/android" | grep -c "aar$" | sed 's/$/ AAR files in dist\/android/'
