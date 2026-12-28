# PaperMono 1 bpp differential refresh

This PocketJS app moves a disk and five bars (1, 2, 4, 8 and 16 pixels wide)
on white and black backgrounds. It starts automatically and stops after eight
round trips. Inspect the paths of the shapes for ghosting before cleaning.

| Control | Action |
| --- | --- |
| KEY1 | Start again from the left without clearing the panel |
| Pause / Resume / Replay | Stop, continue or replay the animation |
| KEY2 or Clean | Pause, clear the panel and redraw the current picture |

Use a PocketJS checkout with `Gray8Class` and the
[JS repaint fix](../../targets/m5stack-papermono/README.md#js-mode-misses-changes-with-esp-rs-197).
From this directory, with ESP-IDF active, run

```sh
export POCKETJS_ROOT=/path/to/pocketjs
bun "$POCKETJS_ROOT/tools/pocket.ts" check
bun "$POCKETJS_ROOT/tools/pocket.ts" build --deploy -- --port <serial-dev>
```

The [host config](./pocket.host.config.ts) selects
[1 bpp updates](../../targets/m5stack-papermono/README.md#1-bpp-differential-updates)
and logs the first three transfers and BUSY times. Each trip takes 20 steps.
A run with every step displayed takes 161 scans including the initial image.
