# Atari 2600

Plays Atari 2600 games on the ColecoVision. Press A on an `.a26` or `.bin` file in the cart's menu and the game starts.

## Controls

- Stick and either fire button: the 2600 joystick.
- Keypad 1 or #: Reset, which starts a game. 2 or \*: Select.
- Keypad 3: the colors. Auto is best for most games. If something is still hard to see, the other two shift every color a little.
- Keypad 4: color or black and white. 5 and 6: the left and right difficulty switches. Both start at B.
- Keypad 7: what's plugged in. It goes through auto, joystick, paddles, keypads and driving. Auto picks by what the game reads.
- Keypad 8: turn the 2600 off and on. A 32 in 1 cart goes to its next game.
- Keypad 9: hold flickering sprites still, or show them as they are.
- Controller 2, or a second USB pad: player 2.
- Paddles: the stick turns them. A mouse turns the first one.
- Games for the 2600's keypads use the console's keypad. Then the left fire button is Reset, the right one is Select, and up on the stick goes back to a joystick.
- A USB pad: the d-pad or left stick is the stick, any face button is fire, + is Reset and - is Select.
- RESET, or both fire buttons and \* held for 2 seconds: back to the cart's menu.

The picture keeps the shape it has on a TV, with a thin black border at each side.

## What it needs

- Games as `.a26` or `.bin` files of up to 256 KB, anywhere on the card. Its folder is `/Atari 2600`.
- For game pads and a mouse, a powered USB hub between them and the cart.

## How it differs from a real 2600

- The picture comes up to 30 times a second. The game itself runs at full speed.
- The 2600's 128 colors become the ColecoVision's 15, two in each row of 8 pixels. Very dark colors can come out black.
- Many games draw their sprites in turns, so they flicker. At 30 pictures a second some would never show, so the plugin holds them still.
- PAL games run at their own 50 frames a second, in PAL colors. Games with more than 192 lines lose plain lines at the edges first, then pairs of lines that look alike are joined.
- The two voices play as the console's three tones and noise. Sampled speech doesn't play.
- Games that need the ARM chip in a modern cart (DPC+, CDF and others) don't run. The plugin says so.

When you go back to the menu, its bottom line shows how the game ran, for example `2600 30/s 0L 10.1ms 100%`: pictures a second, lists the console had to run twice, the time a frame took, and the game's speed.

## Credits

- The TIA's drawing follows 6502.ts by Christian Speckner and contributors, MIT: <https://github.com/6502ts/6502.ts>
- The carts follow MAME's, by Fabio Priuli and Cowering, and the colors MAME's TIA, by Wilbert Pol and Stefan Jokisch, BSD 3-Clause: <https://github.com/mamedev/mame>
- Parrot Cart plugin template, SDK and `lib/`, by the Parrot Cart contributors, MIT: <https://github.com/plasticbugs/parrot-plugin-template>
- TinyUSB, by Ha Thach and contributors, MIT: <https://github.com/hathach/tinyusb>
- OGX-Mini's Xbox pad drivers, by wiredOpposite, OpenStickCommunity, Jason Skuby and Ryan Wendland, MIT: <https://github.com/wiredopposite/OGX-Mini>
- Raspberry Pi Pico SDK, BSD 3-Clause: <https://github.com/raspberrypi/pico-sdk>

Atari 2600 is a trademark of its owner. This plugin isn't made or approved by them.

## License

BSD-3-Clause. See LICENSE, and `src/LICENSE-MAME` and `src/LICENSE-6502TS` for the parts from those projects. THIRD-PARTY.md lists the parts that came from other projects.

## Building

To build `build/A2600.CVP`:

```sh
cmake -B build -G Ninja \
  -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build
```

- docs/getting-started.md: installing the tools, and using the card
- docs/testing.md: `test/run.sh a2600 a2600-game a2600-open a2600-core` tries it on a model of the console, with a small program of our own
- docs/simulator.md: `sim/run.sh src` plays it in a window
- docs/BENCH.md: how fast it is, and how to measure it
- tools/stills/stills.sh: makes a picture of each of your own games, for a game browser to come
