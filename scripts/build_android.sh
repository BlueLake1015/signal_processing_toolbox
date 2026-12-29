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
    echo "$abi: $(stat -c %s "$root/dist/android/$abi/lib/libXvSignal.so") bytes"
  ) &
  pids+=($!)
done
for pid in "${pids[@]}"; do wait "$pid" || exit 1; done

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
python3 -I - "$package" "$aar" <<'PYTHON'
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
echo "$aar"
