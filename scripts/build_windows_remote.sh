#!/bin/bash
# Builds XvSignal with Visual Studio on a Windows PC that can be reached with SSH, and fetches the result.
#   scripts/build_windows_remote.sh [-d C:/XvSignal-src] [-v "vs2022 vs2026"] [-- ssh options] user@host
# Example: scripts/build_windows_remote.sh -- -i ~/.ssh/id_rsa administrator@192.168.1.5
set -euo pipefail

folder=C:/XvSignal-src
versions="vs2022 vs2026"
while getopts "d:v:h" option; do
  case $option in
    d) folder=$OPTARG ;;
    v) versions=$OPTARG ;;
    *) sed -n '2,4p' "$0"; exit 1 ;;
  esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || { sed -n '2,4p' "$0"; exit 1; }
root=$(cd "$(dirname "$0")/.." && pwd)
windows=${folder//\//\\}

echo "Copying the source to $folder"
mingw=() # see build_mingw_plugins.sh
[ ! -d "$root/dist/windows-mingw-plugins" ] || mingw=(dist/windows-mingw-plugins)
(cd "$root" && tar -cz --exclude=.git "${mingw[@]}" CMakeLists.txt CMakePresets.json ./*.md cmake examples include plugins scripts src tests third_party tools) |
  ssh "$@" "(if not exist $windows mkdir $windows) & tar -xzf - -C $folder"

# Both at the same time, each with half of the processors
pids=()
for version in $versions; do
  log=$(mktemp)
  (ssh "$@" "set XVSIG_JOBS=8& $windows\\scripts\\build_windows.bat $version" >"$log" 2>&1 && result=ok || result=FAILED
   echo "== $version: $result"
   if [ $result = ok ]; then grep -E "warning|tests passed|Finished" "$log" | sort -u | tail -n 15
   else grep -E "error|FAILED|Failed|not found" "$log" | sort -u | head -n 40; tail -n 15 "$log"; fi
   echo "   full log: $log"
   [ $result = ok ]) &
  pids+=($!)
done
status=0 # the libraries for the plugins have to be there: scripts/get_libraries.ps1 on that PC
for pid in "${pids[@]}"; do wait "$pid" || status=1; done
[ $status = 0 ] || exit 1

mkdir -p "$root/dist"
ssh "$@" "tar -czf - -C $folder/dist $(printf 'windows-x64-%s ' $versions)" | tar -xz -C "$root/dist"
ls -d "$root"/dist/windows-*
