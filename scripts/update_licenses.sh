#!/bin/bash
# Writes THIRD_PARTY_LICENSES.md from the licence files of the submodules. Run it after updating them.
set -euo pipefail
cd "$(dirname "$0")/.."
{
  echo "# Licences of the libraries inside XvSignal"
  echo
  echo "XvSignal contains these libraries in binary form. All of them may be used in closed source"
  echo "programs, if this file is passed on with the program. libplacebo is under the LGPL: a closed program"
  echo "has to use XvSignal as a shared library (DLL or .so), which its users may replace, and the source code"
  echo "of that library, with all changes, has to be available to them."
  for entry in zimg:COPYING libyuv:LICENSE highway:LICENSE lcms2:LICENSE libsamplerate:COPYING speexdsp:COPYING \
               libebur128:COPYING signalsmith-stretch:LICENSE.txt signalsmith-linear:LICENSE.txt signalsmith-dsp:LICENSE.txt \
               pffft:LICENSE.txt libplacebo:LICENSE; do
    name=${entry%%:*}
    module=$name
    [ -d "third_party/$name" ] || module="plugins/$name" # shared with a plugin
    file="$(git config -f .gitmodules "submodule.$module.path")/${entry#*:}"
    [ -f "$file" ] || { echo "$file is missing" >&2; exit 1; }
    printf '\n## %s\n\n%s\n\n```\n' "$name" "$(git config -f .gitmodules "submodule.$module.url" | sed 's/\.git$//')"
    sed 's/[[:space:]]*$//' "$file"
    printf '```\n'
  done
} >THIRD_PARTY_LICENSES.md
