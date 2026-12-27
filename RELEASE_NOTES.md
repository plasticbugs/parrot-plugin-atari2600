The first version. It plays Atari 2600 games at full speed, with joysticks, paddles, keypads and USB pads.

- Start the plugin for a list of the games in `/Atari 2600`, as `.a26`, `.bin` or `.zip` files. Rest on a game and it plays in its picture's place. The cart makes the pictures itself.
- Keypad 1 changes between a list, one big picture and six small ones. Keypad 2 makes a favorite.
- A USB mouse works as a paddle. Controller 2 or a second pad is player 2.
- Two shades that would come out as the same color are told apart. Keypad 3 has more colors to try for each game.
- PAL and NTSC games both run at their own speed in their own colors, on any console. If the plugin guesses a game's colors wrong, the fourth step of keypad 3 uses the other ones.
- `TITLES.DAT`, below, gives the list full names, years and makers. Put it in `/Atari 2600`.

What doesn't work: the third and fourth paddles, sampled speech, and carts with an ARM chip (DPC+, CDF). Very dark colors can come out black.

The plugin has no games in it. BSD 3-Clause, with parts under the MIT license. `TITLES.DAT` is CC0. THIRD-PARTY.md has the list.
