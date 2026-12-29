# m5_bsp_papermono

ESP-IDF board support for the M5Stack PaperMono (C153) and PaperMono Lite
(C153-Lite): an ESP32-S3R8 with a 3.97" 480×800 e-paper panel. The public API
is `include/m5_papermono/bsp.h` and `epd.h`. The component has no PocketJS
dependency.

- Targets: `esp32s3` only.
- ESP-IDF: `>=6.0,<6.3`.
- Registry dependencies: none.
- Panel state in PSRAM uses 915 KB in grayscale mode or about 192 KB in 1 bpp mode.
- Compiled with `-Wall -Wextra -Werror`.

## In @pocketjs/targets

| Role | Where |
| --- | --- |
| Native module | `m5stackPaperMonoBsp` from `@pocketjs/targets/m5stack-papermono` |
| Host module | `m5stackPaperMonoHost` (`../../host/m5_target_papermono`): the panel as a PocketJS display |
| Driver module | `m5stackPaperMonoDrivers` (`../../modules/m5_papermono_drivers`): `battery`, `backlight`, `tone`, `power` and `epaper` |
| Board target | `m5stackPaperMono`, see [the board's README](../../README.md) |
| Standalone use | Add this directory to `EXTRA_COMPONENT_DIRS` and `m5_bsp_papermono` to `REQUIRES` |

## API

| Function | What it does |
| --- | --- |
| `m5_papermono_init` | Power, I2C, keys, touch, front light (off), buzzer, panel. The panel clears in the background |
| `m5_papermono_key(1 or 2)` | True while the key is down |
| `m5_papermono_touch_read` | One contact in pixels of the portrait screen; from one task, every 8 to 20 ms |
| `m5_papermono_frontlight_set/get` | 0 to 100 %; the duty is the square of it |
| `m5_papermono_battery_read` | Voltage, level from the voltage (3.3 to 4.2 V), external power (PM1 `PWR_SRC` 0x04, bit 0 USB or bit 1 the 5 V port; bit 2 is the battery) |
| `m5_papermono_buzzer(hz, volume)` | Square wave, 40 to 12000 Hz; 0 ends it |
| `m5_papermono_power_off` | The PM1 switches the board off; the picture stays |
| `m5_papermono_i2c` | The internal bus, for devices this component does not drive |
| `m5_papermono_epd_write(row, column, block)` | A 32×32 block with a black mask and, in grayscale mode, four planes of ink when still |
| `m5_papermono_epd_commit` | After the last block of a frame |
| `m5_papermono_epd_clean` | Clear the whole screen and restore the latest content |
| `m5_papermono_epd_rest` | Wait until everything is shown, then switch the panel's supply off |
| `m5_papermono_epd_chart` | [Gray patches](#measuring-the-grays) or 16 dot densities in 1 bpp mode |
| `m5_papermono_epd_stats_get` | Scans, measured frame time, time spent on the last scan's data |

A block that is written with what it already shows costs a comparison and
causes no scan.

## Pins

| Signal | Connection |
| --- | --- |
| SSD1677 (SPI2, 40 MHz, mode 0) | MOSI GPIO14, SCLK GPIO15, CS GPIO16, DC GPIO17, BUSY GPIO18 (high: busy) |
| SSD1677 reset / supply | IOE1 IO5 / IOE1 IO3 |
| Internal I2C (I2C_NUM_0) | SDA GPIO47, SCL GPIO48 |
| FT6336G touch | I2C 0x38 at 400 kHz, interrupt GPIO4, reset IOE1 IO6, supply IOE1 IO13 |
| PM1 power management | I2C 0x6E at 100 kHz |
| IOE1 I/O expander | I2C 0x4F at 100 kHz |
| Front light | PM1 GPIO3, PWM channel 0, 5 kHz |
| KEY1 / KEY2 | GPIO2 / GPIO3, active low, internal pull-ups |
| Buzzer | GPIO42, LEDC timer 3, channel 7 |

The SSD1677 data sheet allows 20 MHz for writes. M5GFX drives this board at
40 MHz, and so does this component.

Not driven here: RX8130 RTC (0x32), BMI270 IMU (0x68), ST25R3916 NFC reader
(0x50, not on the Lite), PDM microphone, SX1262 radio, microSD, the RGB LED.

## The panel

### Orientation

The controller's source lines are the rows of the portrait screen and its gate
lines are the columns: RAM X is y, RAM Y is x, both count up, and the highest
bit of a byte is its first row. The bits of a block's words are in that order.

### 1 bpp differential updates

`CONFIG_M5_PAPERMONO_EPD_1BPP=y` selects the fixed 105-byte LUT in
[`src/epd_diff.c`](./src/epd_diff.c). Each changed picture fills both SSD1677
RAM planes. Command `0x26` takes the previous picture and `0x24` the new one.
In RAM, black is 0 and white is 1. The panel task sets VCOM register `0x2c`
to `0x30` and loads the LUT with command `0x32`. The two bits select the
following sequence at rate code F.

| Old / new | First 10 frames | Next 10 frames | Final frame |
| --- | --- | --- | --- |
| 0 / 0 or 1 / 1 | VSS | VSS | VSS |
| 0 / 1 | White | White | VSS |
| 1 / 0 | Black | Black | VSS |

The application draws into one 48,000-byte image and publishes changed blocks
to a second image at commit. The panel task keeps two more images for the
last completed scan and the one in progress. It advances the pair only after
BUSY ends successfully. Commits during a scan replace the pending image.
Sending both planes in full prevents a difference from a previous scan from
driving a pixel twice.

Startup and recovery use a separate clear waveform of 34 frames each of
black, white, black and white, then one frame at VSS. The next update starts
from white. Cleaning is manual in this mode. It returns the image to white
before the clear and restores the latest committed image afterwards.

### Default grayscale mode

The following sections on charge, gray levels and automatic cleaning describe
the default mode.

The waveforms in the panel's memory take 0.3 s and more, and the controller
does not accept a new picture while one runs. This component writes its own
waveform (command 0x32) for each scan:

- **A scan is short.** It drives 2 frames (small areas) or 4 frames (large
  areas) of 5 ms and ends with 1 frame at 0 V. The controller's shortest frame
  is 5 ms; 4.92 ms were measured, and a scan takes less than 0.05 ms besides
  its frames.
- **Every pixel has its own direction.** Two RAM bits per pixel select one of
  four voltage sequences: rest, towards black, towards white, and towards white
  for half the scan. The component computes them before each scan from what the
  pixel shows and what it should show. A pixel turns around in the next scan;
  it does not finish the way it was on.
- **Only the blocks that move are sent.** Per block column, one window from
  its first to its last row.

A pixel is black after 28 frames, which are 14 short or 7 long scans. It looks
dark after about 10 of them, so motion is visible from the first scans on.
Content that moves on earlier leaves gray edges. M5GFX's `text` and `fast`
waveforms drive black for 28 frames at the same voltage. With 12 frames this
panel's black was a grainy gray.

Black from short scans is speckled, black from long ones is even. So a block that
has not changed for 300 ms gets 8 more frames in long scans, up to 36.

A scan has one waveform for all of the screen, so what moves elsewhere gets long
scans too, every 32 ms instead of every 21 ms, and stands still for 50 ms while grays
develop. A block therefore waits for 3 s without a change while other blocks
change. All blocks that are still by then go together.

### Charge

Each pixel has a number, its charge: the time it was driven towards black minus
the time it was driven towards white, in thirds of a 4.92 ms frame. White is less
than one frame, black is 28 frames or more, and deep black 36 or more. The two
source voltages are +15 V and -15 V, so the number is also the direct current the
pixel has taken. It cannot leave 0 to 39⅔ frames for any content, and a white
screen has less than one frame left.

| Voltage | Value |
| --- | --- |
| VGH | 20 V |
| VSH1 / VSL | +15 V / -15 V |
| VCOM | -1.2 V |

These are the values of M5GFX's `text` waveform for this board. The voltage
sequences are this component's own.

### Grays

A block that has not changed for 300 ms goes to deep black where it has grays. Two
more scans then take those pixels back towards white. A scan has four codes per
pixel, and one of them is rest, so two scans have 16 combinations:

| | 0 | 1 | 2 | 3 |
| --- | --- | --- | --- | --- |
| First scan, frames | 0 | 3⅓ | 4 | 8⅔ |
| Second scan, frames | 0 | 1⅓ | 2⅓ | 3⅓ |

`drive_grays` in `src/epd_drive.c` has the pair for each of the 14 grays. Inks 4
and 11, the grays of a 2-bit picture, are done after the first scan (8⅔ and 4
frames), and the second one is left out when a block has no others.

The sum of a pair does not say how light it is: a frame of the second scan does more
than one of the first. Photographs of earlier pairs had 3 + 2 frames lighter than
4⅓ + 1, and 4 + 2⅔ lighter than 5⅔ + 1⅓. So the pairs are in an order that does not
depend on how much more it is. From one gray to the next lighter one, one scan gets
longer and the other stays, or the second gets longer in place of the first, or the
sum grows by a frame or more.

The thirds come from the controller's frame rate code. It is set per group of a
waveform, and code 6 is 4/3 as long as code 8:

| Code | ms | Code | ms | Code | ms | Code | ms |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | 65.5 | 4 | 9.83 | 8 | 4.92 | C | 8.73 |
| 1 | 39.3 | 5 | 7.86 | 9 | 26.2 | D | 7.15 |
| 2 | 19.6 | 6 | 6.56 | A | 15.7 | E | 6.06 |
| 3 | 13.1 | 7 | 5.62 | B | 11.2 | F | 5.24 |

These were measured on this board; the data sheet does not list them. The finer
steps matter because most of the change from black to white happens between 4 and
9 frames.

Grays come from black because they are speckled from white: 3 to 8 frames towards
black move the ink of neighboring pixels by different amounts. In a photograph of
an earlier chart, the brightness within a patch varied by 12 % for a middle gray
from white and by 5 % for one from black, and by 21 % and 7 % for a dark one.

A gray is always reached from deep black, because its tone depends on where the
pixel comes from. So a gray area turns dark before its grays appear, and content
that moves has no grays: a pixel shows its bit of `black` until its block is
still. The darkest grays have almost the charge of black. A pixel that leaves one
for black and has no room for more charge goes to white first.

### Ghosting

A block that has changed 24 times is cleaned when it has been still for 5 s:
to black, to white, and back to its content, together with the blocks that have
changed 12 times. While other blocks change it waits until it has been still
for 30 s: cleaning takes long scans, and what moves may soon come back to it.

`m5_papermono_epd_clean` cleans the whole screen and activates the ink first,
as M5GFX's `quality` waveform does. When all pixels are black, one scan turns
them to white and back six times, 98 ms each way (5 frames at frame rate code 2,
19.6 ms measured). It has no net direct current, and because it starts with white,
no charge leaves its range on the way. Then follow white and the
content. All of it takes about 3 s, of which the turns are 1.2 s. The
controller takes no new content during the turns, so blocks that are cleaned by
themselves go without them: other blocks may be moving.

The panel starts with the same turns, then black and white for 36 frames each:
1.6 s.

### Supply

The analog supply stays on for 3 s after the last scan, because switching it on
delays the next change.

## Measuring the grays

`m5_papermono_epd_chart` shows two sets of patches, five across, in reading order:

| Place | Content |
| --- | --- |
| Three rows | black and the 14 grays, as the engine makes them |
| Band below them | white, the last of the 16 tones |
| Two rows below the band | 4, 5, 6, 7, 8, 10, 13, 17 and 23 frames towards white from deep black, in one scan; then deep black |

The upper set should get lighter from patch to patch, in about even steps to the eye. The
lower set begins again with a dark gray. It gives the brightness over the frames,
from which other pairs for `GRAY_WINDOWS` and `drive_grays` in `src/epd_drive.c`
follow.

Compare patches in a photograph right beside their common border: the light is the
same there, which it is not across the screen, least of all with the front light on.
The pairs come from three photographs of charts with earlier pairs, measured that
way, and a fit in which one scan loses its first frames and a second one has a rate
of its own. White reflected 11 to 12 times the light of black.

A photograph of the pairs above, without front light, had every patch lighter than
the one to its left:

| Tone from 0, black, to 15, white | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Lighter than the tone before by, % | 21 | 23 | 17 | 25 | 6 | 21 | 13 | 24 | 11 | 29 | 26 | 13 | 11 | 8 | 9 |

Tones 5 and 10 begin a row, so they have no common border with the tone before. Their
steps are the mean of five ways over other borders, which gave -8 to 14 % for tone 5
and 23 to 33 % for tone 10. The largest step to the eye is the one to tone 10.

`CONFIG_M5_PAPERMONO_EPD_LOG=y` logs the scans per second every 5 s.

## Sources

| Source | Revision | Used for |
| --- | --- | --- |
| [m5stack/M5GFX](https://github.com/m5stack/M5GFX) | `be9e38f` | Power-up order, SSD1677 registers and voltages, front light |
| [m5stack/M5PM1](https://github.com/m5stack/M5PM1) | `315d289` | PM1 registers |
| [m5stack/M5IOE1](https://github.com/m5stack/M5IOE1) | `8401119` | IOE1 registers |
| [m5stack/M5PaperMono-UserDemo](https://github.com/m5stack/M5PaperMono-UserDemo) | `ae6cd52` | Pin assignment, touch and key polarity |
| [ciniml/paper_name_plate](https://github.com/ciniml/paper_name_plate) | `7eac75d` | Cross-check of the RAM orientation; no code |
| [Free-Ink/freeink-sdk](https://github.com/Free-Ink/freeink-sdk) | `1bab21a` | Frame rate code, and about 10 frames for most of the change; no code |
| [zephray/paperboy](https://gitlab.com/zephray/paperboy) | `e70b293` | The idea: a state per pixel, updated every scan; no code |

SSD1677 data sheet, revision 1.0, Solomon Systech.

## Licences

The code is MIT. `licenses/` has the texts of the sources it derives from:
M5PM1, M5IOE1 and M5GFX (MIT), and LovyanGFX, on which M5GFX is based
(FreeBSD).
