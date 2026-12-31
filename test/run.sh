#!/bin/sh
# test/run.sh -- everything about the kit that a Mac can check.
#
#   test/run.sh [example ...]      default: the template's plugin and every example
#
# For each plugin:
#   1. its own main.c is built for the Mac and run against models of the
#      console, the card, the pads and the PSRAM (test/host/host.c), with a
#      script of inputs; what it showed, played, sent and wrote is checked
#   2. the lists it sent the console are played to the SDK's real Z80
#      kernel in headless MAME (tools/mame-replay.sh), and MAME's picture
#      must be the model's, pixel for pixel
# and for the card examples, on FAT16, FAT32 and exFAT images made by
# tools/mkcard.sh (hdiutil on a Mac), macOS's own fsck and a mount afterwards.
# On Linux, with dosfstools and mtools, the FAT16 and FAT32 cards in an MBR
# (the ones tools/new-plugin.py's tests make) work too: fsck.fat checks
# them and mtools reads the save. exFAT and GPT images need a Mac, and are
# skipped elsewhere. NO_HDIUTIL=1 takes the Linux way on a Mac.
#
# Output in $TMPDIR/parrotcart-test (pictures: */screen.png).
# NO_MAME=1 skips step 2. Step 2 needs mame, sjasmplus and the ColecoVision
# BIOS, coleco.zip (MAME's name for it), which the kit doesn't have. Put
# coleco.zip in a folder of your own and name that folder in MAME_ROMPATH:
#   MAME_ROMPATH=$HOME/mame/roms test/run.sh
# or put it where MAME already looks: the rompath in its mame.ini, or with
# no mame.ini, a roms folder in the folder you run this from. Without it,
# step 2 is skipped and the script says why.
# What this can't check is the cart itself: USB, the real card, the PSRAM
# chip, timing on the bus. docs/testing.md has the console test plan.
set -e
kit=$(cd "$(dirname "$0")/.." && pwd)
out=${TMPDIR:-/tmp}/parrotcart-test
mkdir -p "$out"
# a name that isn't a test here would run nothing and pass: say so instead
names=$(sed -n 's/^if wanted \([A-Za-z0-9_-]*\);.*/\1/p' "$0" | sort -u)
for want in "$@"; do
    printf '%s\n' "$names" | grep -qx -- "$want" || {
        echo "test/run.sh: no test called \"$want\". The tests:" $names >&2
        exit 2
    }
done
nl='
'
status=0
have_mame=1
[ -n "$NO_MAME" ] && have_mame=0
command -v mame >/dev/null 2>&1 && command -v sjasmplus >/dev/null 2>&1 || have_mame=0
[ $have_mame = 1 ] || echo "(no MAME step: NO_MAME is set, or mame or sjasmplus isn't installed)"
# is the BIOS where MAME looks? (asked headless, as tools/mame-replay.sh runs MAME)
. "$kit/tools/mame/bios.sh"
if [ $have_mame = 1 ] && ! bios_check; then
    have_mame=0
    echo "(no MAME step, so the lists aren't played to the real kernel:"
    printf '%s\n' "$bios_why" | sed 's/^/  /'
    echo "  docs/testing.md has more.)"
fi

# run NAME DIR [build options] [patterns] -- with PC_* in the environment;
# then the log must match each pattern (grep -E), and must not match a
# pattern that starts with ! ('!psg.* F0': no such line). The build options come
# first, as test/host/build.sh and sim/run.sh take them, for a plugin with
# sources outside DIR: --src PATTERN, --vendor PATTERN (someone else's
# code: no UBSan, no warnings), --include DIR, --define NAME[=V]. (sh keeps
# a function's PC_*=... after it returns: they are cleared, so one run's
# script isn't the next's.)
# A frame plugin whose lists run back to back says so in its CMakeLists.txt
# (parrotcart_frames(TARGET BACK_TO_BACK)), or PC_BACK_TO_BACK=1 here: the
# model and the MAME step then check that the console goes straight from
# one list into the next, instead of failing lists longer than a frame.
run() {
    run_one "$@"
    unset PC_SCRIPT PC_END PC_CARD PC_OPEN PC_ID PC_NO_PSRAM PC_NO_LAUNCH PC_BACK_TO_BACK PC_B2B_T PC_B2B_PSG PC_NEED0 PC_NEED1 PC_NEED2 PC_NEED3
}
run_one() {
    name=$1; dir=$2; shift 2
    o=$out/$name
    rm -rf "$o"; mkdir -p "$o"
    printf '%s\n' "$name"
    # the build's options, a line each (so a value keeps its spaces), and no globbing until build.sh
    bopts=
    while [ $# -gt 1 ]; do
        case "$1" in --src|--vendor|--include|--define) bopts="$bopts$1$nl$2$nl"; shift 2 ;; *) break ;; esac
    done
    [ -d "$dir" ] || { echo "  (not here: $dir)"; return 0; }
    set -f; IFS=$nl
    # shellcheck disable=SC2086
    if ! "$kit/test/host/build.sh" "$dir" "$o/run" $bopts 2>"$o/build.log"; then built=0; else built=1; fi
    set +f; IFS=' 	'"$nl"
    if [ $built = 0 ]; then
        echo "  the Mac build FAILED:"; sed 's/^/    /' "$o/build.log" | head -20; status=1
        unset PC_SCRIPT PC_OPEN PC_CARD PC_NO_PSRAM PC_END PC_BACK_TO_BACK PC_B2B_T PC_B2B_PSG PC_NEED0 PC_NEED1 PC_NEED2 PC_NEED3; return 0
    fi
    if grep -v '^ld: warning' "$o/build.log" | grep -q 'warning:'; then echo "  FAIL: warnings:"; grep 'warning:' "$o/build.log" | sed 's/^/    /' | head; status=1; fi
    PC_OUT=$o "$o/run" || status=1
    # (sh keeps a function's VAR=value prefixes set after it: not into the next run)
    unset PC_SCRIPT PC_OPEN PC_CARD PC_NO_PSRAM PC_END PC_BACK_TO_BACK PC_B2B_T PC_B2B_PSG PC_NEED0 PC_NEED1 PC_NEED2 PC_NEED3
    log_check "$o/log.txt" "$@" || status=1
    python3 -I "$kit/tools/png256.py" check "$o/screen.png" >/dev/null || { echo "  FAIL: screen.png isn't a 256x192 screenshot"; status=1; }
    if [ $have_mame = 1 ]; then
        if "$kit/tools/mame-replay.sh" "$o/lists.bin" "$o" 120 >"$o/mame.log" 2>&1 &&
           python3 -I "$kit/tools/png256.py" same "$o/screen.png" "$o/mame-256x192.png" >>"$o/mame.log" 2>&1; then
            echo "  MAME: the real kernel shows the same picture ($(grep -o '[0-9]* of [0-9]* lists run' "$o/mame.log"))"
            if grep -q 'longer than their TV frame' "$o/mame.log" && ! grep -q 'replay: 0 lists took longer' "$o/mame.log"; then
                echo "  FAIL in MAME: $(grep 'longer than' "$o/mame.log")"; status=1
            fi
            if grep -q 'lists back to back' "$o/mame.log"; then
                if grep -q ' 0 of them followed by a wait' "$o/mame.log"; then
                    echo "  MAME: $(grep -o '[0-9]* lists back to back' "$o/mame.log"), none followed by a wait"
                else echo "  FAIL in MAME: $(grep 'back to back' "$o/mame.log" | sed 's/^replay: //')"; status=1; fi
            fi
        else
            echo "  FAIL in MAME:"; tail -3 "$o/mame.log" | sed 's/^/    /'; status=1
        fi
    fi
}

# log_check LOG PATTERN... -- LOG must match each pattern (grep -E), and
# not one that starts with !; 1 if it doesn't, saying why
log_check() (
    log=$1; shift
    ok=0
    for want in "$@"; do
        case $want in
        !*) ! grep -Eq -- "${want#!}" "$log" ||
                { echo "  FAIL: $log has: ${want#!}"; grep -E -- "${want#!}" "$log" | head -3 | sed 's/^/    /'; ok=1; } ;;
        *) grep -Eq -- "$want" "$log" || { echo "  FAIL: nothing in $log matches: $want"; ok=1; } ;;
        esac
    done
    exit $ok
)

wanted() { [ -z "$ONLY" ] && return 0; case " $ONLY " in *" $1 "*) return 0 ;; esac; return 1; }
ONLY="$*"

# The card helpers leave the caller's variables alone: each runs in a
# subshell, ( ... ), so the names it uses are its own, and a check that
# fails sets status=1 through its exit code.

# a card image: FILESYSTEM:LAYOUT:NAME -> $out/card-NAME.cdr, from a small
# tree, with more folders and files if asked:
#   card SPEC [/FOLDER ...] [FILE=/PATH ...]
# a FILE=/PATH copies FILE (on this computer) to /PATH on the card, making
# its folders: card "MS-DOS FAT32:MBRSPUD:game" "$out/game.rom=/GAMES/Game one.rom".
# FILESYSTEM and LAYOUT are hdiutil's names; tools/mkcard.sh makes it (a
# plugin's own cards too: it gives the volume a name, which hdiutil needs
# when the folder's name is longer than 11 characters)
card() (
    fsname=${1%%:*}; rest=${1#*:}; layout=${rest%%:*}; cname=${rest#*:}
    shift
    tree=$out/tree
    rm -rf "$tree" "$out/card-$cname.cdr"
    mkdir -p "$tree/NOTES" "$tree/PLUGINS"
    for d in "$@"; do
        case $d in
        *=/*) src=${d%%=/*}; dst=/${d#*=/}     # (first: FILE is often a full path)
            [ -f "$src" ] || { echo "  FAIL: card: no file $src"; exit 1; }
            mkdir -p "$tree$(dirname "$dst")"; cp "$src" "$tree$dst" ;;
        /*) mkdir -p "$tree$d" ;;
        *) echo "  FAIL: card: $d is neither /FOLDER nor FILE=/PATH"; exit 1 ;;
        esac
    done
    printf 'Hello from the card.\nThis is the first file.\n' > "$tree/A first file.txt"
    i=1; : > "$tree/NOTES/Long story.txt"
    while [ $i -le 60 ]; do echo "Line $i of a story long enough to scroll, and to wrap around the screen's 30 columns." >> "$tree/NOTES/Long story.txt"; i=$((i + 1)); done
    case $fsname in "MS-DOS FAT16") fs=fat16 ;; "MS-DOS FAT32") fs=fat32 ;; *) fs=exfat ;; esac
    case $layout in GPT*) lay=gpt ;; *) lay=mbr ;; esac
    "$kit/tools/mkcard.sh" "$tree" "$out/card-$cname.cdr" $fs $lay
)

# hdiutil detach, again with -force if the disk is busy (Spotlight, or
# another test's attach at the same moment)
detach() { hdiutil detach -quiet "$1" 2>/dev/null || { sleep 1; hdiutil detach -quiet -force "$1"; }; }

# without hdiutil (Linux): the first partition's byte offset in an MBR image
part_offset() { python3 -I -c 'import struct,sys; d=open(sys.argv[1],"rb").read(512); print(struct.unpack_from("<I", d, 454)[0] * 512 if d[510:512] == b"\x55\xaa" else 0)' "$1"; }
# (NO_HDIUTIL=1: the Linux way on a Mac too, with Homebrew's dosfstools
# and mtools)
have_hdiutil=0
[ -n "${NO_HDIUTIL:-}" ] || ! command -v hdiutil >/dev/null 2>&1 || have_hdiutil=1
# a card spec only a Mac can make (exFAT, or GPT): say so, and skip it
mac_only() {
    [ $have_hdiutil = 0 ] || return 1
    case $1 in ExFAT:*|*:GPT*) echo "  (skipped on this computer: $1 needs a Mac's hdiutil)"; return 0 ;; esac
    return 1
}

# macOS's opinion of an image the plugin wrote to: fsck (card_fsck NAME FS,
# FS as hdiutil names it: "MS-DOS FAT32", ExFAT)
card_fsck() { fsck_card "$@" || status=1; }
fsck_card() (
    cname=$1; fs=$2
    img=$out/card-$cname.cdr
    if [ $have_hdiutil = 0 ]; then
        # (Linux: fsck.fat on a copy of the partition, as it takes no offset)
        case $fs in ExFAT) echo "  FAIL: an exFAT card needs a Mac's hdiutil"; exit 1 ;; esac
        command -v fsck.fat >/dev/null 2>&1 || { echo "  FAIL: no fsck.fat: install dosfstools (and mtools)"; exit 1; }
        off=$(part_offset "$img")
        dd if="$img" of="$out/fsck-$cname.part" bs=512 skip=$((off / 512)) 2>/dev/null
        fsck_ok=1
        fsck.fat -n "$out/fsck-$cname.part" >"$out/fsck-$cname.log" 2>&1 || { echo "  FAIL: fsck.fat"; fsck_ok=0; }
        rm -f "$out/fsck-$cname.part"
        [ $fsck_ok = 1 ] && [ $# = 2 ] && echo "  fsck.fat: clean"
        [ $fsck_ok = 1 ]
        exit
    fi
    dev=$(hdiutil attach -nomount -readonly "$img" | awk '$1 ~ /s[0-9]+$/ {d = $1} END {print d}')
    whole=${dev%s*}
    fsck_ok=1
    case $fs in ExFAT) fsck_exfat -n "$dev" >"$out/fsck-$cname.log" 2>&1 || { echo "  FAIL: fsck_exfat"; fsck_ok=0; } ;;
                *) fsck_msdos -n "$dev" >"$out/fsck-$cname.log" 2>&1 || { echo "  FAIL: fsck_msdos"; fsck_ok=0; } ;; esac
    detach "$whole"
    [ $fsck_ok = 1 ] && [ $# = 2 ] && echo "  macOS: fsck clean"
    [ $fsck_ok = 1 ]
)

# card_fsck, then the save file's bytes: 512 of them, starting with MAGIC,
# a run count at byte 8 (card_check NAME FS RUNS [/PATH/OF.SAV MAGIC]:
# /SDCARD.SAV and PCSAVE1)
card_check() { check_card "$@" || status=1; }
check_card() (
    cname=$1; fs=$2; runs=$3; save=${4:-/SDCARD.SAV}; magic=${5:-PCSAVE1}
    ok=1
    fsck_card "$cname" "$fs" quiet || ok=0
    img=$out/card-$cname.cdr
    mnt=$out/mnt-$cname
    mkdir -p "$mnt"
    if [ $have_hdiutil = 1 ]; then
        hdiutil attach -quiet -readonly -nobrowse -mountpoint "$mnt" "$img"
        file=$mnt$save
    else
        # (Linux: mtools copies the save out, the partition at its byte offset)
        file=$out/save-$cname.bin
        rm -f "$file"
        MTOOLS_SKIP_CHECK=1 mcopy -n -i "$img@@$(part_offset "$img")" "::$save" "$file" 2>/dev/null || true
    fi
    got=$(python3 -I -c 'import struct,sys; d=open(sys.argv[1],"rb").read(); print(len(d), d[:len(sys.argv[2])].decode(), struct.unpack_from("<I", d, 8)[0])' "$file" "$magic" 2>&1) || true
    [ $have_hdiutil = 0 ] || detach "$mnt"
    if [ "$got" = "512 $magic $runs" ]; then echo "  $([ $have_hdiutil = 1 ] && echo macOS || echo fsck.fat): fsck clean, $save is 512 bytes, run $runs"
    else echo "  FAIL: $save on the card: $got (wanted run $runs)"; ok=0; fi
    [ $ok = 1 ]
)

# test/b2b, made wrong on purpose: the model must fail it with PATTERN
# (b2b_fails NAME LIST_T BLANK_WRITES PATTERN [K]: K, its sound as 100
# writes of K bytes), and MAME see the gaps
b2b_fails() {
    o=$out/$1
    rm -rf "$o"; mkdir -p "$o"
    printf '%s\n' "$1"
    "$kit/test/host/build.sh" "$kit/test/b2b" "$o/run" 2>"$o/build.log" || { echo "  the Mac build FAILED"; status=1; return 0; }
    if PC_OUT=$o PC_END=500 PC_BACK_TO_BACK=1 PC_B2B_T=$2 PC_B2B_VB=$3 PC_B2B_PSG=${5:-0} "$o/run" >"$o/out.txt"; then
        echo "  FAIL: the model passed it"; status=1
    elif grep -q "$4" "$o/out.txt"; then
        echo "  the model fails it, as it should: $(grep -o "$4" "$o/out.txt" | head -1)"
    else
        echo "  FAIL: the model failed it for something else:"; head -3 "$o/out.txt" | sed 's/^/    /'; status=1
    fi
    if [ $have_mame = 1 ] && [ "$3" = 0 ]; then
        "$kit/tools/mame-replay.sh" "$o/lists.bin" "$o" 60 >"$o/mame.log" 2>&1 || true
        if grep -q ' [1-9][0-9]* of them followed by a wait' "$o/mame.log"; then
            echo "  MAME: $(grep -o '[0-9]* of them followed by a wait' "$o/mame.log")"
        else echo "  FAIL in MAME: no wait seen"; tail -3 "$o/mame.log" | sed 's/^/    /'; status=1; fi
    fi
}

# ---- the plugin in src/ (tools/new-plugin.py rewrites this part) ----
# Each run fails on any rule the models see (test/host/host.c). After a
# run's folder, add what your plugin's log must show, as grep -E patterns:
# its note ('note "Saved"'), PSG bytes ('psg 9F'), MIDI ('midi 90 3C'). A
# pattern that starts with ! must not show ('!psg.* F0').
# card() puts files of yours on a card image too, FILE=/PATH:
#   card "MS-DOS FAT32:MBRSPUD:fat32" "$out/game.rom=/GAMES/GAME.ROM"
lib2600="--src ../lib/arcade/arcscreen.c --src ../lib/arcade/arclist.c --include ../lib"
lib2600="$lib2600 --src ../sdk/firmware/revc/sdk/cvfont.c"
if wanted a2600; then                                       # no card
    # shellcheck disable=SC2086
    PC_END=3000 PC_SCRIPT="500:joy=up+fire 900:joy= 1200:key=5 1500:key= 2000:joy=fire2 2300:joy= 2400:joy2=left+fire 2600:joy2= 2700:key2=3 2900:key2=" \
        run a2600 "$kit/src" $lib2600 "note \"Atari 2600: can't read the card\"" 'back to the menu'
fi
if wanted a2600-game; then                                  # a small program of our own, played, and to the browser and back
    python3 "$kit/test/a26/mkrom.py" "$out/test.a26"
    card "MS-DOS FAT32:MBRSPUD:fat32" "$out/test.a26=/Atari 2600/TEST.A26"
    # shellcheck disable=SC2086
    PC_CARD=$out/card-fat32.cdr PC_OPEN="/Atari 2600/TEST.A26" PC_END=12000 \
        PC_SCRIPT="2500:joy=left+fire 2800:joy= 3000:pad=right+south 3300:pad= 3500:mouse=40,20,1,0 3700:key=5 3800:key= 4000:key=8 4100:key= 4200:key=9 4300:key= 4500:key=3 5800:key= 6000:snap=browser 7000:joy=fire 7200:joy=" \
        run a2600-game "$kit/src" $lib2600 'usb: the port is a host' 'note "2600 [0-9]*/s' 'psg 80' 'back to the menu'
fi
if wanted a2600-types; then                                 # keypad 7, what's plugged in: every type by 7 alone, and a keypad game keeps its 7
    python3 "$kit/test/a26/mkrom.py" "$out/test.a26"
    python3 "$kit/test/a26/mkrom.py" "$out/keys.a26" keys
    card "MS-DOS FAT32:MBRSPUD:fat32" "$out/test.a26=/Atari 2600/TEST.A26" "$out/keys.a26=/Atari 2600/KEYS.A26"
    # a joystick game, from the console's keypad (up was used before), a USB keyboard and a USB pad's up
    # shellcheck disable=SC2086
    PC_CARD=$out/card-fat32.cdr PC_OPEN="/Atari 2600/TEST.A26" PC_END=18500 \
        PC_SCRIPT="2500:joy=up 2600:joy= 3000:key=7 3100:key= 3200:snap=s1 3500:key=7 3600:key= 3700:snap=s2 4000:key=7 4100:key= 4200:snap=s3 4500:key=7 4600:key= 5800:snap=s4 6000:joy=up 6100:joy= 6200:snap=s5 7000:key=7 7100:key= 7400:key=7 7500:key= 8000:key=7 8950:snap=s6 9150:snap=s7 9300:key= 9800:snap=s8 10300:key=7 10400:key= 10500:snap=s9 11000:key=7 11100:key= 11200:snap=s10 11600:keydown=24 11700:keyup=24 12100:keydown=24 12200:snap=s11 13900:snap=s12 14000:keyup=24 14300:keydown=24 15500:snap=s13 15600:keyup=24 16000:keydown=24 16100:keyup=24 16300:keydown=24 16400:keyup=24 16600:keydown=24 16700:keyup=24 16900:keydown=24 17000:keyup=24 17100:snap=s14 17300:pad=up 17400:pad= 17500:snap=s15" \
        run a2600-types "$kit/src" $lib2600 'back to the menu'
    python3 -I "$kit/test/a26/seen.py" "$out/a2600-types" s1=JOYSTICKS s2=PADDLES "s3=KEYPADS: HOLD 7 FOR NEXT" s4= s5=JOYSTICKS s6= \
        "s7=DRIVING CONTROLLERS" "s8=DRIVING CONTROLLERS" "s9=AUTO CONTROLS" s10=JOYSTICKS "s11=KEYPADS: HOLD 7 FOR NEXT" s12= \
        "s13=DRIVING CONTROLLERS" "s14=KEYPADS: HOLD 7 FOR NEXT" s15=JOYSTICKS || status=1
    # a keypad game: 7 held for 3 seconds is the game's. Once 7 has changed the type, its taps are the game's and a second goes on
    # shellcheck disable=SC2086
    PC_CARD=$out/card-fat32.cdr PC_OPEN="/Atari 2600/KEYS.A26" PC_END=17000 \
        PC_SCRIPT="3000:key=7 5900:snap=k1 6000:key= 6500:joy=up 6600:joy= 6700:snap=k2 7000:key=7 7100:key= 7200:snap=k3 7500:key=7 7600:snap=k4 8700:key= 9400:key=7 9600:key= 9900:snap=k5 10300:key=7 11500:snap=k6 11600:key= 12000:key=7 12100:key= 12200:snap=k7 12700:key=7 13900:snap=k8 14000:key= 14400:key=7 14500:key= 14700:key=7 14800:key= 15500:joy=right 16250:snap=k9 16300:joy=" \
        run a2600-types-keys "$kit/src" $lib2600 'back to the menu'
    python3 -I "$kit/test/a26/seen.py" "$out/a2600-types-keys" quiet:2500-2950 tone:3100-5950 k1= quiet:6100-6450 k2=JOYSTICKS k3=PADDLES \
        "k4=KEYPADS: HOLD 7 FOR NEXT" quiet:7600-9350 tone:9500-9600 quiet:9700-10250 k5= tone:10400-11200 "k6=DRIVING CONTROLLERS" \
        "k7=AUTO: HOLD 7 FOR NEXT" quiet:12150-12650 tone:12800-13600 k8=JOYSTICKS "k9=HOLD IT FOR THE GAMES" || status=1
fi
if wanted a2600-drive; then                                 # Atari's driving controller as the paddles, in both ports
    python3 "$kit/test/a26/mkrom.py" "$out/paddles.a26" paddles
    card "MS-DOS FAT32:MBRSPUD:fat32" "$out/paddles.a26=/Atari 2600/PADDLES.A26"
    knob() { python3 -I "$kit/test/a26/knob.py" "$@"; }
    # up and down alone do nothing. 14 steps show what it is and move nothing, then 4 go a quarter of a turn (71 rows), with
    # bounces too. Each way to change the speed. A knob in port 2 is the second paddle. The keypad
    # of port 2 does for it, only when it's known. Left on the stick: it's a joystick again
    # shellcheck disable=SC2086
    PC_CARD=$out/card-fat32.cdr PC_OPEN="/Atari 2600/PADDLES.A26" PC_END=17000 \
        PC_SCRIPT="2900:snap=d0 3000:joy=up 3100:joy= 3150:joy=down 3250:joy= 3300:joy=up 3400:joy= 3500:joy=down 3600:joy= 3650:key2=5 3750:key2= 3800:snap=d1 $(knob 3900 14 50) 4700:snap=d2 $(knob 5000 4 80 from=2) 5700:snap=d3 $(knob 6000 -4 80 bounce from=2) 6700:snap=d4 7000:keydown=10 7100:keyup=10 7200:snap=d5 $(knob 7300 4 80 from=2) 7900:snap=d6 $(knob 8000 -4 80 from=2) 8600:pad=rs 8700:pad= 8800:snap=d7 $(knob 9000 4 80 from=2) 9600:snap=d8 9700:key=x 10400:key= 10450:snap=d9 $(knob joy2 10900 14 50) 11800:snap=d10 $(knob joy2 12000 4 80 from=2) 12700:snap=d11 12750:key2=5 12850:key2= 12900:snap=k5 13000:joy=left 13100:joy= 13120:key2=6 13220:key2= 13300:snap=d12 13400:snap=k6 $(knob 13500 4 80 from=2) 14200:snap=d13" \
        run a2600-drive "$kit/src" $lib2600 'back to the menu'
    python3 -I "$kit/test/a26/seen.py" "$out/a2600-drive" d0:90:181-181 d1= d1:90:181-181 "d2=DRIVING CONTROLLER: MEDIUM" d2:90:176-176 \
        d3:90:109-111 d4:90:181-181 "d5=DRIVING CONTROLLER: FAST" d6:90:38-40 "d7=DRIVING CONTROLLER: SLOW" d7:90:176-176 d8:90:145-147 \
        "k5=LEFT DIFFICULTY A" "k6=LEFT DIFFICULTY A" "d9=DRIVING CONTROLLER: MEDIUM" d10:40:182-182 d11:40:109-111 d11:90:145-147 d12:90:160-168 d13:90:160-168 || status=1
fi
if wanted a2600-list; then                                  # the browser, from no pictures: three games, one in a zip in a folder, one spoiled
    python3 "$kit/test/a26/mkrom.py" "$out/test.a26"
    python3 "$kit/test/a26/mkrom.py" "$out/pal.a26" pal
    python3 -c 'import sys; sys.stdout.buffer.write(bytes([0x4C, 0, 0xF0]) + bytes(4089) + bytes([0, 0xF0, 0, 0xF0]))' > "$out/blank.bin"    # it does nothing for ever
    rm -f "$out/pal.zip" && (cd "$out" && python3 -m zipfile -c pal.zip pal.a26)
    card "MS-DOS FAT16:MBRSPUD:fat16" "$out/test.a26=/Atari 2600/Test one.a26" "$out/pal.zip=/Atari 2600/More/Test two.ZIP" "$out/blank.bin=/Atari 2600/Blank.bin"
    # shellcheck disable=SC2086
    PC_CARD=$out/card-fat16.cdr PC_END=80000 \
        PC_SCRIPT="1500:snap=list 2000:joy=down 2050:joy= 3000:key=2 3100:key= 9000:key=1 9100:key= 10000:snap=big 10100:key=1 10200:key=" \
        run a2600-list "$kit/src" $lib2600 'usb: the port is a host' "cvf_on_exit's function" 'back to the menu'
    card_fsck fat16 "MS-DOS FAT16"
    "$kit/test/a26/run.sh" build && got=$("${TMPDIR:-/tmp}/parrotcart-a26/store" "$out/card-fat16.cdr")
    if [ "$got" = "2 pictures, 1 favorites, view 2" ]; then echo "  the card has $got"
    else echo "  FAIL: the card has $got"; status=1; fi
fi
if wanted a2600-open; then
    python3 "$kit/test/a26/mkrom.py" "$out/test.a26"
    card "MS-DOS FAT32:MBRSPUD:fat32" "$out/test.a26=/Atari 2600/TEST.A26"
    # shellcheck disable=SC2086
    PC_CARD=$out/card-fat32.cdr PC_OPEN="/A first file.txt" PC_END=2500 \
        run a2600-open "$kit/src" $lib2600 "note \"2600: THAT ISN'T A 2600 GAME" 'back to the menu'
fi
if wanted a2600-core; then                                  # the 2600 itself (test/a26/test.c)
    echo "== a2600-core"
    "$kit/test/a26/run.sh" || status=1
fi
# ---- the examples ----
# (left out with examples/: tools/new-plugin.py --examples keeps them)

[ $status = 0 ] && if [ $have_mame = 1 ]; then echo "all checks passed (pictures: $out/*/screen.png)"
else echo "all checks passed on the models, with no MAME step (above: why) (pictures: $out/*/screen.png)"; fi
exit $status
