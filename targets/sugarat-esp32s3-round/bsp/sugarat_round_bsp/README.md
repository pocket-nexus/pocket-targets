# sugarat_round_bsp

ESP-IDF board support for the Sugarat ESP32-S3 Round Badge, upstream product
id `sugarat-esp32s3-round`: the SDGOODS ESP32-S3 round badge (谷仓次元屏)
used by the deotamade Sugarat kit. The public API is
`include/sugarat/round.h`. The component has no PocketJS dependency.

- Targets: `esp32s3` only (`REQUIRED_IDF_TARGETS` and `targets` in
  `idf_component.yml`).
- ESP-IDF: `>=6.0,<6.3`. No registry dependencies; I2C uses the
  `i2c_master` driver.
- Compiled with `-Wall -Wextra -Werror`.

## In @pocketjs/targets

| Role | Where |
| --- | --- |
| Native module | `sugaratRoundBsp` from `@pocketjs/targets/sugarat-esp32s3-round` |
| Driver module | `sugaratRoundDrivers` (`../../modules/sugarat_round_drivers`): native provider of the standard driver interfaces `battery`, `backlight`, `tone`, `power`, `imu` and `button` (instance `key`); part of the base target |
| Board target | `sugaratRound`, host id `sugarat-esp32s3-round` (JS default, AOT): `../../host/main.c` drives the ST77916 through `pocket_display_esp_lcd` with two full-frame PSRAM buffers, 24-row DMA transfers and TE pacing (`sugarat_round_display_wait_refresh`) |
| Standalone use | Add this directory to `EXTRA_COMPONENT_DIRS` and `sugarat_round_bsp` to `REQUIRES` |

## Naming in the Sugarat family

Sugarat is a product family; this board is one member. Each member gets the
upstream product id as its host id and directory, and its own C prefix:

| Item | This board | Next member (example) |
| --- | --- | --- |
| Host id, `targets/` directory, import path | `sugarat-esp32s3-round` | `sugarat-<chip>-<form>` |
| Exports | `sugaratRound`, `sugaratRoundBsp`, `sugaratRoundDrivers` | `sugarat<Form>…` |
| ESP-IDF components | `sugarat_round_bsp`, `sugarat_round_drivers` | `sugarat_<form>_bsp`, `sugarat_<form>_drivers` |
| C symbols, header | `sugarat_round_*`, `SUGARAT_ROUND_*`, `sugarat/round.h` | `sugarat_<form>_*`, `sugarat/<form>.h` |

- Driver instance names are what applications depend on, so members use the
  same ones for the same hardware: `battery`, `backlight`, `tone`, `power`,
  `imu`, and `key` for a single key (`keyA`, `keyB`, … when there are
  several).
- Interfaces that only Sugarat devices provide use the `sugarat.` namespace
  (`sugarat.mic`); their capability is `driver.sugarat.<name>`.
- The chip drivers (ST77916, CST816, QMI8658) stay in this BSP until a second
  member uses them; they then move to a shared component.

## Files

| File | Content |
| --- | --- |
| `include/sugarat/round.h` | Public API: pins, `sugarat_round_init`, backlight, refresh timing, touch, key, battery, power-off, IMU, audio. |
| `src/board.c` | `sugarat_round_init`: power, display, I2C bus, touch and IMU probes. |
| `src/board.h` | Private declarations shared by the source files. |
| `src/display.c` | Panel power and reset, QSPI bus and panel IO, ST77916 init, TE output and edge timestamps, black clear, LEDC backlight. |
| `src/st77916.c`, `src/st77916.h` | ST77916 `esp_lcd_panel_t` from SDGOODS (Apache-2.0), with `esp_lcd_panel_st77916_tx_param` added. |
| `src/st77916_vendor_init.inc` | The 184-entry vendor init table from SDGOODS (Apache-2.0), unchanged. |
| `src/touch.c` | CST816 reset, probe and polled read with the panel coordinate mapping. |
| `src/imu.c` | QMI8658 probe, configuration and 12-byte sample read, mapped to the device frame. |
| `src/power.c` | Power latch, key, USB detect, battery ADC with curve-fitting calibration. |
| `src/audio.c` | I2S0 speaker output and the amplifier sequence. |
| `licenses/` | Apache-2.0 text and the NOTICE of SDGOODS-ESP32S3. |

## Board facts

ESP32-S3R8: 240 MHz, 8 MB octal PSRAM at 80 MHz, 32 MB quad flash (DIO,
80 MHz in the SDGOODS builds). One external port: USB-Serial-JTAG on GPIO19/20.

| Signal | Connection |
| --- | --- |
| ST77916 QSPI (SPI2, 80 MHz, mode 0) | SCLK GPIO40, D0 GPIO46, D1 GPIO45, D2 GPIO42, D3 GPIO41, CS GPIO21 |
| ST77916 reset / TE | GPIO9 (active low) / GPIO18 (input, pull-up, rising edge) |
| Panel power | GPIO12, low = on |
| Backlight | GPIO13, LEDC low-speed timer 0 channel 0, 13-bit, 5 kHz |
| I2C (I2C_NUM_1, 400 kHz) | SDA GPIO11, SCL GPIO10, internal pull-ups; CST816 0x15, QMI8658 0x6B |
| CST816 reset / interrupt | GPIO5 / GPIO4 (not used; polled) |
| Power latch | GPIO7, high keeps the board powered |
| Key | GPIO6, active low, internal pull-up; also powers the board while held |
| Battery | GPIO8 = ADC1 channel 7, 12 dB, divider x3 |
| USB 5 V detect | GPIO14, input without pull, high = present |
| Speaker I2S0 | MCLK GPIO15 (384 x fs), BCLK GPIO48, WS GPIO38, DOUT GPIO47 |
| Speaker amplifier | GPIO3, active high (also the JTAG strap pin) |
| Microphone I2S1 | BCLK GPIO16, WS GPIO2, DIN GPIO17 (32-bit mono, left slot) |
| Unassigned | GPIO1, GPIO39 (no header on the case) |

GPIO45 (LCD D1) is the VDD_SPI strap; it must be low at reset.

## Power-up sequence

`sugarat_round_init`:

1. GPIO7 output high (latch), GPIO6 key input with pull-up, GPIO14 input,
   ADC1 channel 7 oneshot with curve-fitting calibration (raw x 3300 / 4095
   when no calibration scheme is available).
2. Panel: GPIO12 low, 10 ms; GPIO9 low 10 ms, high, 50 ms.
3. SPI2 in quad mode, `max_transfer_sz` from the configuration or
   360 x 32 x 2 bytes; panel IO at 80 MHz, queue depth 2, 32-bit commands,
   8-bit parameters.
4. ST77916: reset (low 10 ms, high, 120 ms), MADCTL 0x60, COLMOD 0x55, the
   vendor table (ends with inversion on, sleep out + 120 ms, display on),
   MADCTL 0x60 again, TE on (0x35 0x00), display on, the 360 x 360 frame
   cleared to black in 32-row strips.
5. TE pin interrupt, LEDC backlight at `config.brightness` (60 % default).
6. I2C master bus; CST816 reset (low 11 ms, high, 50 ms) and probe; QMI8658
   WHO_AM_I (0x05) and configuration.

## Display

Commands use the 32-bit command word `(0x02 << 24) | (cmd << 8)` with
parameters on one data line; pixels use `(0x32 << 24) | (0x2C << 8)` on four
lines. MADCTL 0x60 (MV | MX) sets the orientation; CASET and RASET start at
0 with no offsets. The panel takes RGB565 high byte first, so the app host
runs with `byte_swap = true`. `mirror`, `swap_xy`, `set_gap` and
`invert_color` are no-ops.

**Refresh timing.** The SDGOODS init table does not enable the TE output;
`sugarat_round_init` sends 0x35 0x00. SDGOODS measured TE on GPIO18 at about
16.45 ms (60.7 Hz) after enabling it. `sugarat_round_display_wait_refresh` accepts
periods of 8..50 ms. Without edges, `pocket_display_esp_lcd` sends rows
without pacing after 50 ms.

## Touch

`sugarat_round_touch_read` reads 5 bytes from register 0x02. Byte 0 bits 0..3 are
the finger count; raw X and Y are 12-bit. Panel coordinates are
`x = raw_y`, `y = 359 - raw_x`, both clamped to 0..359. The hardware gesture
register (0x01) is not read.

## IMU

QMI8658 CTRL1 0x40, CTRL2 0x25 (±8 g, ODR code 5), CTRL3 0x75 (±2048 dps,
ODR code 5), CTRL5 0x77 (low-pass on), CTRL7 0x43 (accelerometer and
gyroscope on), then 30 ms. A sample is 12 bytes from AX_L (0x35), little
endian. Axis map to the device frame (+X right, +Y up, +Z out of the screen):
`{2, -1, 3}`.

## Power

The key powers the board while it is held; the latch keeps it powered after
release. `sugarat_round_power_off` drives the latch low, so power is cut when the
key is released. On USB power the supply stays on; the driver module then
enters deep sleep with ext0 wake on the key. Battery level is linear from
3000 mV (0 %) to 4280 mV (100 %), the SDGOODS launcher mapping. **The board
has no charge-status pin.** GPIO14 as USB detect comes from one SDGOODS
board revision file (kit `plays/sugarat-star-drop`, measured 2026-11-25).

## Audio

I2S0 master, Philips, 16 kHz, 16-bit stereo; mono content is written to both
slots. No codec. `sugarat_round_audio_write` plays 80 ms of silence, sets GPIO3,
and plays 50 ms more silence before the first samples; `sugarat_round_audio_idle`
plays 60 ms of silence and clears GPIO3. The SDGOODS kit notes that samples
above about 9000 crackle on this speaker; the tone driver peaks at 8000.

## Flash layout

`../../partitions.csv` uses the lower 16 MiB (`CONFIG_ESPTOOLPY_FLASHSIZE_16MB`):
nvs 0x9000, phy_init 0xF000, factory 0x10000 (12 MiB), storage (FAT). The
SDGOODS `appdata` partition at 0x1000000 is outside the table and is not
written. Flashing replaces the SDGOODS launcher and its on-device partition
table; restore them with the SDGOODS tools.

## Sources

| Source | Revision | Files |
| --- | --- | --- |
| [SDGOODS/SDGOODS-ESP32S3](https://github.com/SDGOODS/SDGOODS-ESP32S3), Apache-2.0 | `5ae3aea0c479c56011a4373a77ef03fa6d46811d` | `lcd/esp_lcd_st77916/*` → `src/st77916.*`; `lcd/st77916_vendor_init.inc`; pins from `include/board_pins.h`; sequences from `lcd/sdgoods_lcd.c`, `src/sdgoods_input.c`, `src/sdgoods_hw_info.c`, `src/sdgoods_power.c`, `src/sdgoods_audio.c`, `components/sdgoods_launcher/src/sdgoods_cc.c` |
| [deotamade/sugarat-hardware-kit](https://github.com/deotamade/sugarat-hardware-kit), Apache-2.0 (firmware) | `e2d2ef00bd85736814eacca1ef4499837f618963` | QMI8658 register values and axis map from `shared/components/sugarat_imu`; GPIO14 USB detect from `plays/sugarat-star-drop/components/sdgoods_board/include/board_pins.h` |

## Licences

Files written for this repository: MIT. `src/st77916.*` and
`src/st77916_vendor_init.inc`: Apache-2.0, Copyright (c) 2026
深圳希德创新网络有限公司 (SDGOODS); `licenses/SDGOODS-NOTICE.txt` must
accompany redistribution. "SDGOODS" and "谷仓" are SDGOODS trademarks, used
here to name the source and the compatible hardware.
