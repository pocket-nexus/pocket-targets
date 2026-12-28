# PaperMono example

A 480×800 app for the [M5Stack PaperMono](../../targets/m5stack-papermono/):
16 tones, a ball in motion, touch, the keys, the front light and the cleaning
of the panel.

| Control | What it does |
| --- | --- |
| Tap, KEY1 | counts up |
| Move / Stop | the ball; it stops by itself after 30 s |
| Light | front light 0, 20, 50, 100 %, stored on the board |
| Clean | the whole screen to black, six quick turns, white and back |
| KEY2 | the chart for measuring the grays, for 60 s ([how to read it](../../targets/m5stack-papermono/bsp/m5_bsp_papermono/README.md#measuring-the-grays)) |

The number at the top right is the scans of the panel per second.

```sh
export POCKETJS_ROOT=/path/to/pocketjs   # with Gray8Class, see the board's README
bun $POCKETJS_ROOT/tools/pocket.ts build --deploy -- --port <serial-dev>
```
