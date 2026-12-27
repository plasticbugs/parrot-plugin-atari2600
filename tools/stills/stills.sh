#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# tools/stills/stills.sh OUT.PIC FOLDER -- the browser's pictures, from the
# games in a folder of yours. The file is for your own card: it shows the
# games' own pictures, so don't publish it.
set -e
[ $# -eq 2 ] || { echo "tools/stills/stills.sh OUT.PIC FOLDER" >&2; exit 2; }
kit=$(cd "$(dirname "$0")/../.." && pwd)
bin=${TMPDIR:-/tmp}/parrotcart-stills
sdk=$kit/sdk/firmware/revc
${CC:-cc} -std=gnu11 -O2 -Wall -Wextra -I"$kit/src" -I"$kit/lib" -I"$sdk/sdk" -I"$sdk/midihello" \
    "$kit/tools/stills/stills.c" "$kit"/src/a26*.c "$kit/lib/arcade/arcscreen.c" "$kit/lib/arcade/arclist.c" -lm -o "$bin"
find -L "$2" -type f \( -iname '*.bin' -o -iname '*.a26' \) -print0 | sort -z | xargs -0 -n 100000 "$bin" "$1"
