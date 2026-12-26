#!/bin/bash
# pack.sh <build folder>: makes the .hrtf files here from the original's HRTF/*.sofa. Needs a C compiler and zlib. The files are
# committed, so only a new release with other sets needs this.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mysofa=$here/../libmysofa/src
mkdir -p "$1"
cc -O2 -w -o "$1/pack" -I "$mysofa/../config" -I "$mysofa/hrtf" "$here/pack.c" "$mysofa"/hrtf/*.c "$mysofa"/hdf/*.c "$mysofa"/resampler/*.c -lz -lm
for sofa in "$here"/../../HRTF/*.sofa; do
    "$1/pack" "$sofa" "$here/$(basename "$sofa" .sofa).hrtf"
done
