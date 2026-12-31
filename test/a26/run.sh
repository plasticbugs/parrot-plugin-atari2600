#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test/a26/run.sh -- the 2600's own tests, with no games (test.c). build: only builds them
set -e
kit=$(cd "$(dirname "$0")/../.." && pwd)
out=${TMPDIR:-/tmp}/parrotcart-a26
mkdir -p "$out"
sdk=$kit/sdk/firmware/revc
core="$kit/src/a26cpu.c $kit/src/a26tia.c $kit/src/a26cart.c $kit/src/a26cv.c $kit/src/a26snd.c $kit/src/a26pic.c"
python3 "$kit/test/a26/mkrom.py" "$out/test.a26"
python3 "$kit/test/a26/mkrom.py" "$out/pal.a26" pal
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" -I"$kit/lib" -I"$sdk/sdk" -I"$sdk/midihello" "$kit/test/a26/test.c" $core \
    "$kit/lib/arcade/arcscreen.c" "$kit/lib/arcade/arclist.c" -lm -o "$out/test"
[ "$1" = build ] || "$out/test" "$out/test.a26" "$out/pal.a26"

# the paddles, turned by a mouse and sticks (paddle.c)
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" "$kit/test/a26/paddle.c" "$kit/src/a26paddle.c" -o "$out/paddle"
[ "$1" = build ] || "$out/paddle"

# Atari's driving controller, and what isn't one (drive.c)
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" "$kit/test/a26/drive.c" "$kit/src/a26drive.c" -o "$out/drive"
[ "$1" = build ] || "$out/drive"

# 60 pictures a second or 30 (rate.c)
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" "$kit/test/a26/rate.c" -o "$out/rate"
[ "$1" = build ] || "$out/rate"

# the small snprintf (fmt.c)
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Wno-format-truncation -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" "$kit/test/a26/fmt.c" -o "$out/fmt"
[ "$1" = build ] || "$out/fmt"

# games in zips (zip.c)
python3 "$kit/test/a26/mkzip.py" "$out/test.a26" "$out/zips"
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" -I"$kit/lib" -I"$sdk/sdk" -I"$sdk/midihello" -I"$sdk" "$kit/test/a26/zip.c" "$kit/src/a26zip.c" -o "$out/zip"
[ "$1" = build ] || "$out/zip" "$out/zips"

# the browser's page moves (page.c)
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" "$kit/test/a26/page.c" -o "$out/page"
[ "$1" = build ] || "$out/page"

# the browser's files, with the power cut at every write (store.c): on a Mac all
# three file systems, elsewhere FAT (tools/mkcard.sh)
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$kit/src" -I"$kit/lib" -I"$sdk/sdk" -I"$sdk/midihello" "$kit/test/a26/store.c" $core "$sdk/sdplayer/fsro.c" \
    "$kit/lib/arcade/arcscreen.c" "$kit/lib/arcade/arclist.c" -lm -o "$out/store"
[ "$1" = build ] && exit 0
rm -rf "$out/tree"
mkdir -p "$out/tree/Atari 2600" "$out/tree/GAMES"
cp "$out/test.a26" "$out/tree/Atari 2600/TEST.A26"
python3 -c 'import random, sys; random.seed(1); sys.stdout.buffer.write(bytes(random.randrange(256) for _ in range(200000)))' > "$out/tree/GAMES/KEEP.ROM"
all="fat16:32 fat32:300"
command -v hdiutil >/dev/null 2>&1 && [ -z "$NO_HDIUTIL" ] && all="$all exfat:32"
for c in $all; do
    "$kit/tools/mkcard.sh" "$out/tree" "$out/store.img" "${c%:*}" mbr "${c#*:}"
    "$out/store" "$out/store.img" /GAMES/KEEP.ROM
done
