#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test/a26/run.sh -- the 2600's own tests, with no games (test.c)
set -e
kit=$(cd "$(dirname "$0")/../.." && pwd)
out=${TMPDIR:-/tmp}/parrotcart-a26
mkdir -p "$out"
sdk=$kit/sdk/firmware/revc
python3 "$kit/test/a26/mkrom.py" "$out/test.a26"
python3 "$kit/test/a26/mkrom.py" "$out/pal.a26" pal
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" -I"$kit/lib" -I"$sdk/sdk" -I"$sdk/midihello" "$kit/test/a26/test.c" "$kit"/src/a26*.c \
    "$kit/lib/arcade/arcscreen.c" "$kit/lib/arcade/arclist.c" -lm -o "$out/test"
"$out/test" "$out/test.a26" "$out/pal.a26"
