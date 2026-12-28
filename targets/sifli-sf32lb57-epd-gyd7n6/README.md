# SiFli SF32LB57 e-paper board (E0470A03)

PocketJS target for the SF32LB57GYD7N6 board with the 4.7 inch E0470A03
e-paper panel. The panel is scanned at 85 Hz while pixels change: a change
starts in the next scan frame, also where another change is still running, and
content that has been still for a second settles on its 16-level gray.

| | |
| --- | --- |
| SoC | SF32LB57GYD7N6, Cortex-M33 at 240 MHz, 16 MB flash, 16 MB PSRAM |
| Display | E0470A03, 684×1216 portrait, 16 grays, TPS65185 supply |
| Logical viewport | 342×608 at density 2 |
| Input | FT5446 touch (one contact), KEY1 as `POCKET_BTN_CROSS` |
| Light | AW99703 frontlight, one string of cool and one of warm LEDs |
| Cadence | 60 or 30 Hz |
| Host ID | `sifli-sf32lb57-epd-gyd7n6` |
| Export | `sifliSf32lb57EpdGyd7n6` from `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6` |
| Sound | NS4150B amplifier on the SoC's DAC |
| Optional modules | `sifliSf32lb57EpdGyd7n6Controls`: frontlight, full refresh and a clock for JavaScript. `sifliSf32lb57EpdGyd7n6Speaker`: a track through the speaker |

## Build and flash

**The target draws in `Gray8Class`, which `@pocketjs/framework` 0.18.0 does not
have.** Until a release has it, name a PocketJS checkout that does and run its
CLI:

```sh
cd examples/epaper-hello
export POCKETJS_ROOT=/path/to/pocketjs   # has POCKET_PIXEL_FORMAT_GRAY8_CLASS
bun $POCKETJS_ROOT/tools/pocket.ts build
bun $POCKETJS_ROOT/tools/pocket.ts build --deploy -- --port <serial-dev> --with-bootloader
```

`--with-bootloader` is needed once, on a board that ran other firmware. An
older PocketJS stops the build with `This PocketJS has no Gray8Class render
target`.

The SiFli SDK needs the E0470A03 waveform table and the SF32LB57 PTM header:
v2.5.2, `release/v2.5` or `main`. v2.5.0 has neither.

## From PocketJS pixels to the panel

The host declares **`display.grayscale`**. A compiler with that capability
bakes opaque textures as one luminance byte per pixel. Transparent images
keep alpha. The renderer copies a matching row of opaque texels into the
strip and assigns the area class. On an older checkout with `Gray8Class`,
the compiler keeps the existing color formats.

**EPIC, the chip's 2D engine, draws those rows** when the PocketJS checkout
defines `POCKET_DISPLAY_GRAY_BLIT`: the renderer hands the display each run of
rows that shows an image one texel per pixel, untinted and at full opacity,
and `host/epd_blit.c` runs the engine for it. With an older checkout the
target builds without the callback and the CPU draws every image.

- **The engine writes RGB565, and the palette makes that a gray and a class.**
  It reads the texels as indices (L8). A palette entry of red 0, green
  `gray >> 5` and blue `gray & 31` is the 16-bit word whose low byte is the
  gray and whose high byte is 0, the area class. The strip is the layer below
  the texels, so an entry of alpha 0 leaves its pixel.
- **256×32 pixels take 13,100 CPU cycles (55 µs at 240 MHz)** with the panel
  idle and 21,100 while it scans: LCDC1 reads the panel state from the same
  PSRAM as the texels. In the film of `examples/epaper-mv` the engine takes 3.2
  to 4.7 cycles per pixel and the rasterizer 8 to 9.5. The six seconds of that
  film that show photographs draw 242 frames instead of 237, with 1.75 s in
  the renderer instead of 1.89 s; frames without images take the same time.
- **The SF32LB57 engine holds one palette of 256 entries.** Writing it takes
  3,100 cycles, once per run of rows whose palette differs from the last.
- **The rasterizer keeps** runs of fewer than 256 pixels and images whose
  palette has an alpha between 0 and 255, which it blends. An image that is
  scaled, turned or tinted is never handed over.
- **At start the host draws 37×7 pixels with the engine**, with a palette and
  without one, and compares them with the rasterizer's bytes. A chip whose
  engine writes other bytes, or does not end the run, keeps the rasterizer
  and prints `the 2D engine does not draw as the rasterizer`. A run that does
  not end later resets the engine, and after three the engine is left alone.
- `compose({ projConf: ["CONFIG_EPD_EPIC_BLIT=n"] })` leaves the engine off.

When blocks settle, the driver can request up to **four repaint rectangles**.
It spends spare rectangles on gaps between groups of blocks, largest saved
area first. Two blocks at opposite ends of a strip then request two blocks
of repaint work instead of all 22.

A `Gray8Class` pixel is a luminance and the class of the content that set it.
The class decides what the pixel shows while it changes; the gray is what it
settles on.

| Class | While it changes | When still |
| --- | --- | --- |
| Area color | 8×8 dot pattern; black below 32, white from 224 | its gray |
| Edge of a shape or glyph | black below 128, else white | its gray |
| Text darker than its background | black, or white at the lightest gray | its gray |
| Text lighter than its background | white, or black at the darkest gray | its gray |

1. **A change** goes to black in 12 scan frames (141 ms) or to white in 14
   (164 ms). A pixel that is asked to turn around starts a full drive to the
   new color in the next frame. A fade turns each dot of the pattern once.
2. **Convergence.** A 32×32 block that has not changed for 1 s and is not at
   its gray is driven there in 46 frames (0.54 s). Writing to it cancels that.
3. **Full refresh.** After 12 screens of changed pixels, once the screen has
   been still for 5 s, the vendor's GC16 waveform redraws every pixel in 48
   frames (0.56 s) and clears ghosting. `epd_display_refresh()` asks for one.
4. **Power.** The high-voltage rails go down 3 s after the last frame. The next
   change waits 53 ms for them.

The panel clears itself to white at boot in 41 frames. The waveforms are chosen
for 22 °C: the board's panel thermistor input gives no valid reading.

An application animates at its cadence. When drawing falls behind, up to four
frames in a row run without being drawn, so that time in the application does
not slow down.

### Motion

Ink takes 12 scan frames (141 ms) to black and 14 (164 ms) to white, after a
pre-pulse of 2. A 56-pixel shape at 480 px/s covers a pixel for 117 ms, so its
drive is cut off: the shape is lighter on its way than where it turns around and
covers pixels longer. `epd_hold` lets the drive finish:

- **A pixel changes at once when a shape reaches it. When the shape leaves
  before the drive ends, the pixel goes back once the drive is about to end:** at
  most one frame later from black and three from white, at 60 Hz.
- The driver finds the shapes itself. A pixel's home is the color it showed for
  the last 0.64 s; a shorter time on the other color is a visit. A change that
  stays is never late.
- Only the area class is held, and only visits of about 32 ms or more. Text and
  thin lines are too narrow to grow.

A longer wait makes the shape longer and hardly darker: ink is 97% black after
117 ms. From the drive codes and an ink curve fitted to a photo of the panel
(`tests/sifli-epd-hold.c`), for a disc of 56 pixels:

| Disc | Length without, with | Color on its way without, with | At the turn without, with |
| --- | --- | --- | --- |
| black, 480 px/s | 69, 77 | 0.91, 0.95 | 0.97, 0.99 |
| black, 240 px/s | 67, 67 | 0.98, 0.98 | 0.99, 1.00 |
| white, 480 px/s | 33, 57 | 0.55, 0.82 | 0.77, 0.97 |

A fast shape stays a little darker at the turn. Moving more slowly than its size
per 141 ms removes the difference.

### What a frame can change

Measured with `examples/epaper-mv` at 240 MHz: a frame takes 3 to 5 ms when
nothing changes, and about 0.2 ms for each 32×32 block of text that is drawn.
60 Hz leaves room for about 60 blocks. The runtime covers a frame's changes with at
most 8 rectangles, and two that touch become one. So the cost of a frame is
that of the rectangles around its changes:

- Let shapes start and end on multiples of 16 logical pixels.
- Keep a gap between things that change in the same frame. A ring costs as much
  as the square around it; two bars cost two bars.
- Create nodes at the start and show them with their opacity. Creating 627
  nodes stopped the frames for 2 s, with the engines still running from flash.
- White blocks that were white before cost little: they are not converted again.
- Content that only moves is not drawn again. The list of `examples/epaper-mv`
  is redrawn every 50 to 60 ms on average while a finger drags it, 17 to 20
  times a second; the longest time between two redraws in a drag was 60 to
  190 ms. Drawing all of it took 110 to 140 ms. JavaScript takes about 11 ms of
  each redraw.

### Content that moves

The runtime compares two draw lists. When a part of the screen has only moved,
it calls `move_pixels` and draws what the move uncovers. `epd_page` keeps what
the application drew, two bits per pixel in 208 KB of PSRAM: moving it is a
shift of words, and the panel gets the pixels that differ.

- An area with a gray from 33 to 221 has a dot pattern that is tied to the
  screen. A part that contains one is drawn again, unless it moves by a multiple
  of 8 pixels in both directions.
- Grays are not in the page. Pixels that moved go to black or white, and the
  block converges when it is still, as after any change.
- **A sliding position is rounded to whole logical pixels**, 2 pixels of the
  panel, so that the two frames differ by a move.

### Memory

| Part | Where | Size |
| --- | --- | --- |
| Code of QuickJS and of the PocketJS engine | PSRAM, copied from flash at start (`host/psram_code.lds`) | 2.4 MB |
| Application package, when it has 4 MB or less | PSRAM, copied from flash at start | 4 MB reserved |
| Panel state, page and the home colors of `epd_hold` | PSRAM | 2.4 MB |

PSRAM fills a cache line in about 50 cycles and flash in about 190. With the
code in flash, a drag of the list took 82 ms per redraw instead of 70.

## Frontlight

The light is off until something sets it. From JavaScript:

```ts
// pocket.host.config.ts
host: sifliSf32lb57EpdGyd7n6.compose({ modules: [sifliSf32lb57EpdGyd7n6Controls] }),

// app.tsx
import { setFrontlight } from "@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/controls";
setFrontlight(60, "warm"); // 0 to 100; "mixed" (default), "cool" or "warm"
```

Native modules call `aw99703_set` (`aw99703.h`). The AW99703 is at address 0x36
of I2C1, which it shares with the TPS65185; pin 53 enables it. The driver sets
20 mA full scale for each string, a 10 µH boost inductor and 11-bit brightness
over I2C on a gamma 2.2 curve of which 100% is half the range. With both strings
each gets 54%. A brightness change is two register writes.

`refreshPanel()` asks for a full refresh. `milliseconds()` is the time since
power-on: after a stall of more than 0.5 s the host drops the frames it is late
for, and an application that keeps time with music has to skip them too.

## Speaker

`sifliSf32lb57EpdGyd7n6Speaker` turns on the SDK's audio server and plays one
track, mono IMA ADPCM without headers. An application brings it with a module of
its own that calls `epd_speaker_set_track` (`examples/epaper-mv/soundtrack/`), and
starts it from JavaScript at a time of `milliseconds()`:

```ts
import { playTrack, stopTrack } from "@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/speaker";
playTrack(milliseconds()! + 1000, 10); // volume 0 to 15
```

A thread above the one that draws keeps 0.2 s in the SDK's cache, so sound does
not stop when a frame is late. It writes silence until the given time. In
`examples/epaper-mv`, `epd_speaker_position` reported the track at most 3 ms away
from it; that counts what the SDK has taken, plus 20 ms for its DMA buffers, and
is not a measurement of the sound. Pin 54 enables the amplifier, which takes
120 ms to start and is off when nothing plays. The audio server and the module
add about 60 KB to the firmware.

## Native modules

A module that lists `sifliSf32lb57EpdGyd7n6Host` in `depends` can include
`sifli_epd_host.h` (runtime, guest, extra input sources) and `epd_display.h`
(`epd_display_refresh`, `epd_display_stats_get`).

## Files

| Path | Content |
| --- | --- |
| `peripherals/epd_e0470a03/` | Panel driver without PocketJS: [README](./peripherals/epd_e0470a03/README.md) |
| `peripherals/ft5446/` | FT5446 driver for the SDK's touch device |
| `peripherals/aw99703/` | Frontlight driver, changed from `bsp_frontlight.c` of [SiFli-EPD-Platform](https://github.com/OpenSiFli/SiFli-EPD-Platform) at 9ecfa95c, Apache-2.0 |
| `boards/sf32lb57-epd-gyd7n6/` | SDK board package: pins, power, clocks, partitions |
| `host/epd_tone.{h,c}` | `Gray8Class` to black/white and 16 grays |
| `host/epd_hold.{h,c}` | Lets the ink settle behind moving shapes |
| `host/epd_page.{h,c}` | What the application drew, for content that moves |
| `host/epd_bytes.h` | Four pixels at a time with the Cortex-M33 DSP instructions |
| `host/epd_blit.{h,c}`, `host/epd_blit_port.h` | Rows of images through EPIC, and the registers it takes |
| `host/epd_display.{h,c}` | PocketJS display output: strips, moves, convergence, full refresh |
| `host/main.c` | Firmware entry |
| `host/psram_code.lds` | Linker script fragment: the engines run from PSRAM |
| `modules/controls/`, `controls.ts` | Frontlight, full refresh and clock for JavaScript |
| `modules/speaker/`, `speaker.ts` | The speaker for JavaScript |
| `boards/sf32lb57-epd-gyd7n6/bsp_audio.c` | Amplifier, changed from `bsp_audio.c` of SiFli-EPD-Platform at 9ecfa95c, Apache-2.0 |
| `proj.conf` | SDK and PocketJS options |

## Limits

- Not supported: the three keys on the ADC, microphone, Wi-Fi, SD card and battery
  readings. Their supplies stay off.
- A pixel that blinks faster than 0.64 s has no settled home color, and
  `epd_hold` treats it by the last one it had. Where text stood before, its
  strokes may stay up to three frames longer than the pixels around them. Keep
  a blinking area on for 12 frames or more.
- The SDK's LCD device and EPIC driver stay off: the panel driver owns LCDC1
  and its interrupt, and `host/epd_blit_port.h` writes EPIC's registers and
  polls its end flag with the interrupt off.
- EPIC draws images only. Its output formats have no pixel of a gray and a
  class: GRAY8 writes one byte for a pixel where the strip has two, and its
  256×32 pixels took 16,600 cycles against 10,100 for RGB565, from RAM to RAM.
  Its blend works on the color fields of RGB565, across which a gray does not
  carry. Fills, text, translucent images and the conversion to the panel stay
  on the CPU.
- `CONFIG_EPD_VCOM_MV` is 2100. Set the value on the panel's label with
  `compose({ projConf: ["CONFIG_EPD_VCOM_MV=…"] })`.

## Where a frame's time goes

`compose({ projConf: ["CONFIG_EPD_PROFILE=y"] })` prints three lines on the
console for each second in which blocks were written, in microseconds of the
thread that runs the application:

| Line | Fields |
| --- | --- |
| `frames=` | frames advanced and `drawn`; `advance` (application and layout), `present` and its parts `draw` (renderer), `tone` (`epd_tone`), `write` (streaming core) and `move`; `after` (convergence and held pixels) |
| `blocks=` | blocks converted and `moved`, `strips`; `retire` of the scan thread, its longest pass and the longest frame interrupt; `overflows` of the frame interrupt |
| `blit=` | the part of `draw` spent in EPIC; runs `drawn` and `declined`, `jobs`, `pixels`, palettes written (`tables`), textures written out of the data cache (`cleans`), `faults` |
