# How fast it is

`tools/armcount` counts what a TV frame's work takes on the cart's
Cortex-M33: the game's frame, the flicker, a picture every second frame and
the list for the console. A frame has 16.77 ms at 150 MHz. The USB task and
handing the list to the console aren't in it.

```sh
tools/armcount/build.sh /tmp/bench.elf test/bench.c src/a26cart.c src/a26cpu.c src/a26snd.c \
    lib/arcade/arcscreen.c lib/arcade/arclist.c --hot src/a26tia.c src/a26cv.c -- -Isrc -Isdk/firmware/revc/midihello
python3 tools/armcount/armcount.py /tmp/bench.elf --load bench_data=GAME.a26 --lists 180 --from 150 --profile
```

`-DBENCH_EVERY=1` after the `--` measures a picture every frame instead.

An ordinary game takes about 70%. The slowest measured take 97% on average
and go over in some frames. The game keeps its speed then, since lists are
ready ahead of the TV, and a picture is left out if it falls behind.

What made the difference:

- The TIA's objects run only when the game touches them, a copy or a gap at
  a time. A color written in the middle of a line waits until the line is
  drawn, so the objects needn't catch up for it.
- The 6507 reads the cart through 64 page pointers. A page with a switch in
  it has none, and only those reads take the slow way.
- Carts that watch the bus (FE, 3F, Supercharger) hook only the addresses
  that matter to them.
