# Atari 2600: plays Atari 2600 games on the ColecoVision.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/A2600.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# Made by tools/new-plugin.py.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(atari_2600 C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built (your
# Mac today, GitHub's release build tomorrow): __DATE__ and __TIME__ come from
# SOURCE_DATE_EPOCH, fixed here (2026-12-26).
set(BUILD_EPOCH 1798243200)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

add_executable(atari_2600 src/main.c src/a26cpu.c src/a26tia.c src/a26cart.c src/a26cv.c src/a26snd.c
               src/a26paddle.c src/a26drive.c src/a26pic.c src/a26store.c src/a26lib.c src/a26shot.c src/a26brow.c src/a26fmt.c src/a26zip.c
               ${PARROTCART_DIR}/lib/arcade/arcscreen.c
               ${PARROTCART_DIR}/lib/arcade/arclist.c)
target_include_directories(atari_2600 PRIVATE src)
# (src/a26fmt.c's small snprintf, not the SDK's)
pico_set_printf_implementation(atari_2600 compiler)
# the 2600 and the picture's loops at full speed, the rest small: it leaves
# more RAM
set_source_files_properties(src/a26tia.c src/a26cv.c PROPERTIES COMPILE_OPTIONS "-O3;-fno-data-sections")
set_source_files_properties(src/a26cpu.c src/a26cart.c ${PARROTCART_DIR}/lib/arcade/arcscreen.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-fno-data-sections")
set_source_files_properties(src/a26pic.c PROPERTIES COMPILE_OPTIONS "-Os")
set_source_files_properties(src/main.c src/a26snd.c src/a26paddle.c src/a26drive.c src/a26store.c src/a26lib.c src/a26shot.c src/a26brow.c src/a26fmt.c src/a26zip.c
                            ${PARROTCART_DIR}/sdk/firmware/revc/sdk/cvfont.c
                            ${PARROTCART_DIR}/sdk/firmware/revc/sdplayer/fsro.c
                            ${PARROTCART_DIR}/sdk/firmware/revc/sdk/cvsd.c
                            ${PARROTCART_DIR}/sdk/firmware/revc/sdk/cvpad.c
                            PROPERTIES COMPILE_OPTIONS "-Os")
parrotcart_frames(atari_2600 CONTROLLER2 DIALS)   # a whole picture every TV frame: the frame kernel,
                                  # reading the console's controller 2 too (cvf_input2)

# The features (docs/features.md). Each one links its code, sets up the
# USB port with only what it needs, and puts its flag in the .CVP's USES:
#   PADS KEYBOARD MOUSE MIDI_IN   the USB port as a host, through a powered hub
#   MIDI_OUT                      the USB port as a MIDI device, on a computer
#   PSRAM                         the 8 MB PSRAM
#   CARD                          the card: files and saves (a plugin with
#                                 OPENS needs it to read its file)
# To add one later, add its word here and its code to src/main.c.
cvfont_use(atari_2600)
cvcart_features(atari_2600 PADS KEYBOARD MOUSE PSRAM CARD)

# The plugin (docs/plugin-rules.md): the ID is yours for good; the version
# is the release's tag without its v.
cvcart_plugin(atari_2600 ID parrotcart.atari2600 NAME "Atari 2600" VERSION 0.1.4 BY "Parrot Cart" USES standalone
              ICON src/icon.txt README README.md FILE A2600.CVP
              HOME "/Atari 2600" OPENS .a26 .bin FILE_ICON src/file_icon.txt)
