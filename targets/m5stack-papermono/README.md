# M5Stack PaperMono

PocketJS target for the M5Stack PaperMono (C153) and PaperMono Lite
(C153-Lite). In the default grayscale mode the panel is scanned about 50 times
a second during motion. A change starts with the next scan, even where another
change is still running. Grays develop when a part of the screen is still.

| | |
| --- | --- |
| SoC | ESP32-S3R8, 16 MB flash, 8 MB PSRAM |
| Display | 3.97" 480×800 e-paper, SSD1677, portrait |
| Logical viewport | 480×800 at density 1 |
| Tones | 16 when still, 4 for text, black and white in motion. Optional 1 bpp mode for all frames |
| Input | FT6336G touch (one contact), KEY1 as `POCKET_BTN_CROSS`, KEY2 as `POCKET_BTN_CIRCLE` |
| Cadence | 60 or 30 Hz |
| Modes | JS (default), AOT |
| Host ID | `m5stack-papermono` |
| Export | `m5stackPaperMono` from `@pocketjs/targets/m5stack-papermono` |
| Drivers | `battery`, `backlight` (the front light), `tone`, `power`, `epaper` |

## Build and flash

**The target draws in `Gray8Class`, which `@pocketjs/framework` 0.18.0 does not
have.** Until a release has it, name a PocketJS checkout that does and run its
CLI:

```sh
cd examples/papermono-hello
export POCKETJS_ROOT=/path/to/pocketjs   # has POCKET_PIXEL_FORMAT_GRAY8_CLASS
bun $POCKETJS_ROOT/tools/pocket.ts build
bun $POCKETJS_ROOT/tools/pocket.ts build --deploy -- --port <serial-dev>
```

An older PocketJS stops the build with `This PocketJS has no Gray8Class render
target`. Flashing replaces the factory firmware.

### JS mode misses changes with esp-rs 1.97

**A PocketJS checkout older than [pocketjs#862](https://github.com/pocket-nexus/pocketjs/pull/862)
stops repainting for seconds at a time in JS mode.** The Xtensa back end of the `esp`
1.97.0.0 toolchain, the one PocketJS pins, compiles the comparison of two frames
wrongly ([espressif/llvm-project#151](https://github.com/espressif/llvm-project/issues/151)):
it loses some of eight comparisons that the SLP vectorizer puts into the boolean
registers. Frames that differ then count as equal. Since that pull request PocketJS
compiles its ESP32-S3 library with `-Cno-vectorize-slp`; update the checkout to get it.

AOT mode is not affected, whatever the checkout: this repository passes the same flag
when it compiles that library for the ESP32-S3
(`kits/esp-idf/components/pocket_app/project_include.cmake`).

## 1 bpp differential updates

Select this mode per application, as in [papermono-diff](../../examples/papermono-diff/).

```ts
import { m5stackPaperMono } from "@pocketjs/targets/m5stack-papermono";

const host = m5stackPaperMono.compose({
  sdkconfig: ["CONFIG_M5_PAPERMONO_EPD_1BPP=y"],
});
```

PocketJS renders the usual `Gray8Class` strips. The host packs the black and
white pixels described in the “While it changes” column below into 1 bpp
images. They keep their dot patterns when still. The panel task pairs the
latest complete image with the last successful scan, skipping identical
images. Only pixels that change color receive a pulse. Call `panel.clean()`
to clear accumulated ghosting and restore the current image.

In a JS run of the example on ESP-IDF 6.0.2, sending both planes took
23.7 ms and BUSY lasted 110.5 ms. The animation advanced about 5.4 times
a second. See the [waveform and RAM layout](./bsp/m5_bsp_papermono/README.md#1-bpp-differential-updates).

## From PocketJS pixels to the panel

A `Gray8Class` pixel is a luminance and the class of the content that set it.

| Class | While it changes | When still |
| --- | --- | --- |
| Area color | 8×8 dot pattern of black and white; black below 32, white from 224 | nearest of 16 tones |
| Edge of a shape or glyph | black below 128, else white | nearest of 4 tones |
| Text darker than its background | black, or white at the lightest gray | nearest of 4 tones |
| Text lighter than its background | white, or black at the darkest gray | nearest of 4 tones |

In the default grayscale mode a still picture has no dot patterns. Its 16
tones are for the grays 0x00, 0x11, 0x22 to 0xff. The steps between them are
[not quite even](./bsp/m5_bsp_papermono/README.md#measuring-the-grays).

| Tones in a block | Scans to develop them |
| --- | --- |
| 0x00, 0x44, 0xbb and 0xff only: 2 bits per pixel | 1 |
| others, too: 4 bits per pixel | 2 |

Text and edges always have the four tones of one scan. An application gets them
for areas, too, by using only those colors, or for any content with
`compose({ sdkconfig: ["CONFIG_M5_TARGET_PAPERMONO_FOUR_TONES=y"] })`.

The dot pattern of moving content accounts for the panel's black, which reflects
7 % of the light that its white does (`host/m5_target_papermono/src/tone.c`).

What it looks like over time:

1. **A change** looks dark or light after about 10 frames of 5 ms and is full
   black or white after 28: 14 scans for a small area.
2. **Black** gets deeper and **grays** develop after 0.3 s without a change in
   their block of 32×32 pixels. The block's gray pixels go through black for
   that: a gray area turns dark for a moment. While something else on the screen
   moves, this waits until the block has been still for 3 s, because it slows
   the motion down for about 0.3 s.
3. **Ghosting** is cleaned by itself where a block has changed 24 times and
   then been still for 5 s, or for 30 s while something else moves.

The mechanism and its limits are in the
[BSP's README](./bsp/m5_bsp_papermono/README.md#the-panel).

### Measured

`examples/papermono-hello` in JS mode with the ball in motion, ESP-IDF 6.0.2:

| | |
| --- | --- |
| Scans | 47 a second, one every 21 ms |
| Application | 58 to 59 frames a second |
| Frame of the panel | 4.92 ms |
| Compute and send a scan's changes | 4 to 7 ms for 10 to 31 blocks |

A change of the whole screen is slower. A scan's changes are 96 KB then, and
computing and sending them took 44 ms with grays on the screen; the SPI bus
accounts for 19 ms of that.

## Advice for applications

- Show motion in black and white. A gray that moves is a dot pattern that
  crawls.
- Stop animations nobody watches. Every scan drives the panel and costs power.
- In grayscale mode a shape that moves on before its pixels have had 14 scans
  has gray edges. Large shapes hide that better than thin ones.

## Drivers

```ts
import { std } from "@pocketjs/targets/drivers";
import { useDriver } from "@pocketjs/targets/drivers/runtime";
import { epaper } from "@pocketjs/targets/m5stack-papermono/drivers";

const light = useDriver(std.backlight);
light.setLevel(50, true);        // the front light in percent; true: also after a restart

const panel = useDriver(epaper); // capability driver.m5stack.epaper
panel.rate();                    // scans per second; 0 while nothing changes
panel.clean();                   // take ghosting off the whole screen
panel.chart(60_000);             // gray patches or dot densities in 1 bpp mode
```

- `battery.charging` is external power with a level below 100 %. The charger's
  own status is not read.
- `power.powerOff()` and `power.sleep(ms)` wait until the panel shows the last
  frame. The keys, a touch and the timer end the sleep.

## Files

| Path | Content |
| --- | --- |
| `bsp/m5_bsp_papermono/` | Board and panel, no PocketJS |
| `host/main.c` | Firmware entry |
| `host/m5_target_papermono/` | `Gray8Class` to the panel's blocks |
| `modules/m5_papermono_drivers/` | Provider of the drivers |
| `drivers.ts` | The `epaper` interface |
| `../../tests/papermono-tone.c` | The tones against their rules |
| `../../tests/papermono-diff.c` | Differential LUT, old and new RAM bytes, and commits during a scan |
