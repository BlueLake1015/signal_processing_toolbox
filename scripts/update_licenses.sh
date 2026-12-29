#!/bin/bash
# Writes THIRD_PARTY_LICENSES.md from the licence files of the submodules. Run it after updating them.
set -euo pipefail
cd "$(dirname "$0")/.."
{
  echo "# Licences of the libraries inside XvSignal"
  echo
  echo "XvSignal contains these libraries in binary form. All of them may be used in closed source"
  echo "programs, if this file is passed on with the program."
  for entry in zimg:COPYING libyuv:LICENSE highway:LICENSE lcms2:LICENSE libsamplerate:COPYING speexdsp:COPYING \
               libebur128:COPYING signalsmith-stretch:LICENSE.txt signalsmith-linear:LICENSE.txt pffft:LICENSE.txt; do
    name=${entry%%:*}
    file="third_party/$name/${entry#*:}"
    [ -f "$file" ] || { echo "$file is missing" >&2; exit 1; }
    printf '\n## %s\n\n%s\n\n```\n' "$name" "$(git config -f .gitmodules "submodule.$name.url" | sed 's/\.git$//')"
    sed 's/[[:space:]]*$//' "$file"
    printf '```\n'
  done
  printf '\n## FidelityFX CAS\n\nhttps://github.com/GPUOpen-Effects/FidelityFX-CAS - the sharpening in src/video/Kernels.cpp is based on ffx_cas.h\n\n```\n'
  sed 's/[[:space:]]*$//' third_party/config/fidelityfx-cas-license.txt
  printf '```\n'
} >THIRD_PARTY_LICENSES.md
