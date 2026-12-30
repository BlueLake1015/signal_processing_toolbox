#!/bin/bash
# Builds, on Linux, the plugins for Windows whose libraries Visual Studio cannot compile: libplacebo,
# WebRTC, VMAF and DeepFilterNet. They work with the XvSignal.dll of Visual Studio.
# Needs g++-mingw-w64-x86-64-posix and the libraries of: scripts/get_libraries.sh x64-mingw
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cmake -S "$root" -B "$root/build-mingw" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$root/cmake/mingw.cmake" \
  "-DXVSIG_PLUGINS=libplacebo;webrtc;vmaf;deepfilter" -DXVSIG_BUILD_TESTS=OFF -DXVSIG_BUILD_EXAMPLES=OFF -DXVSIG_BUILD_TOOLS=OFF >/dev/null
cmake --build "$root/build-mingw" -j "${XVSIG_JOBS:-$(nproc)}"
rm -rf "$root/dist/windows-mingw-plugins" && mkdir -p "$root/dist"
cp -r "$root/build-mingw/bin/xvsignal" "$root/dist/windows-mingw-plugins" # with their data
x86_64-w64-mingw32-strip "$root"/dist/windows-mingw-plugins/*.dll
cmake --install "$root/build-mingw" --prefix "$root/build-mingw/install" >/dev/null
cp -r "$root/build-mingw/install/share/doc/XvSignal/licenses" "$root/dist/windows-mingw-plugins/"
ls "$root/dist/windows-mingw-plugins"
