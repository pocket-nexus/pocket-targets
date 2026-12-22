# Kindle Paperwhite 5 BSP (`kindle_kpw5_bsp`)

Standalone Linux C11 board support package for the **Amazon Kindle Paperwhite 5**
(11th generation, 6.8" 300 PPI Carta 1200, MediaTek MT8110 Bellatrix/Malbec).
This directory has no PocketJS dependency and compiles cleanly under
`-std=c11 -Wall -Wextra -Werror`.

## Hardware facts (verified on hardware, FW 5.16.9)

| Subsystem | Device / Interface | Details |
| --- | --- | --- |
| SoC | MediaTek MT8110 (`Bellatrix`) | Dual-core ARM Cortex-A53 (`armv7l`, VFPv4, NEON), 474 MiB RAM |
| OS / Kernel | Linux `4.9.77-lab126` | 32-bit ARM hard-float (`armhf`, glibc 2.20); host links static musl |
| Display | `/dev/fb0` (`hwtcon_v2`) | ED068KC5/C6 6.8" Carta 1200, 1236×1648 visible (1248×3296 virtual), stride 1248 B, 8-bit grayscale (`Y8`, `0`=black, `255`=white), 300 PPI |
| EPDC ioctls | `MXCFB_SEND_UPDATE_MTK` (`0x4060462e`) | 96-byte `mxcfb_update_data_mtk`, `TEMP_USE_AMBIENT` (4096), waveforms `DU`(1), `GC16`(2), `GL16`(3), `GLR16`(4), `A2`(6), `GCK16`(8), `GLKW16`(9), `AUTO`(257), optional hardware swipe |
| EPDC markers | `MXCFB_WAIT_FOR_ANY_UPDATE_COMPLETE_MTK` (`0xc0044637`) | Returns up to 64 finished markers, blocks up to 2 s; the driver stores 512 and logs an overflow when nobody collects them |
| Panel info | `MXCFB_GET_PANEL_INFO_MTK` (`0x80704630`) | Waveform filename (`400_B110_HLCE01_ED068KC5C6_TC`), VCOM (mV), live panel temperature (°C), temp zone |
| Touch | `/dev/input/event1` (`pt_mt`) | Parade TrueTouch MT Type-B capacitive panel, `ABS_MT_SLOT` 0..31, `ABS_MT_POSITION_X` 0..1235, `ABS_MT_POSITION_Y` 0..1647, `ABS_MT_PRESSURE` 0..255, `ABS_MT_TOUCH_MAJOR` 0..255, grabbed with `EVIOCGRAB` |
| Power key | `/dev/input/event0` (`bd71828-pwrkey`) | `KEY_POWER` via Rohm BD71828 PMIC |
| Frontlight | `com.lab126.powerd` / `fp9966-bl0`, `fp9966-bl1` | Dual-tone cold + warm LED channels (intensity 0..24, warmth `currentAmberLevel` 0..24; raw PWM 0..2047) |
| Battery / PMIC | `/sys/class/power_supply/bd71827_bat` | Capacity (%), charging status, voltage (µV), current (µA), temp (°C), cycles |
| Lid sensor | `/sys/devices/platform/eink_hall/hall_hw_state` | Magnetic sleep-cover Hall sensor |

## Panel behavior

Measured on one device at 25 °C (FW 5.16.9, `ED068KC5C6`) by timing the ioctls
and reading the driver's work buffer back with `MXCFB_GET_WORK_BUFFER`:

- **`UPDATE_MODE_PARTIAL` drives only the pixels whose gray level differs from
  the previous update.** A loose rectangle around a small change leaves the
  other pixels in it alone. It also leaves their ghosting in place, whatever the
  waveform.
- **`UPDATE_MODE_FULL` drives every pixel in the rectangle.** Removing ghosting
  from unchanged pixels needs a FULL update.
- **`EPDC_FLAG_FORCE_MONOCHROME` turns every gray pixel in the rectangle black
  or white**, including unchanged ones. The BSP does not set it. For `DU` and
  `A2`, write 0 or 255 to the pixels that change.
- **Updates that drive different pixels run at the same time**, even when their
  rectangles overlap. A PARTIAL update that drives a pixel still in flight waits
  for it. A FULL update over pixels in flight reports completion early and does
  not drive those pixels.
- **Submission takes 20–35 ms per update, independent of its area.** Updates
  sent back to back are submitted one after the other, 15–18 ms apart.

| Waveform | Send to completion |
| --- | --- |
| `A2` | 120 ms |
| `DU` | 214 ms |
| `GL16` | 297 ms |
| `GLR16` | 300 ms |
| `GC16` | 367 ms |

## Public API

| Function | Purpose |
| --- | --- |
| `kindle_kpw5_bsp_open` / `kindle_kpw5_bsp_close` | Open and mmap `/dev/fb0`, discover and grab `pt_mt`, open `bd71828-pwrkey` |
| `kindle_kpw5_fb_width` / `height` / `stride` | Query visible geometry and framebuffer row stride |
| `kindle_kpw5_fb_blit_y8` | Copy an 8-bit grayscale rectangle into the mapped framebuffer |
| `kindle_kpw5_fb_refresh` | Submit an `MXCFB_SEND_UPDATE_MTK` update: PARTIAL or FULL, optional swipe |
| `kindle_kpw5_fb_wait_submission` / `wait_complete` | Wait until one update has read the framebuffer / has finished |
| `kindle_kpw5_fb_wait_any` | Collect the markers of finished updates; may block in one thread while another submits |
| `kindle_kpw5_panel_info_get` | Read live panel temperature, VCOM and waveform ID |
| `kindle_kpw5_input_poll` | Drain MT Type-B touch contacts and power key state |
| `kindle_kpw5_frontlight_get` / `set_intensity` / `set_warmth` | Read and write frontlight brightness and warmth (0..24) |
| `kindle_kpw5_power_get` | Read battery telemetry and Hall lid state |

## Sources and references

- Amazon Kindle MT8110 Linux kernel (`4.9.77-lab126`) `hwtcon_v2` framebuffer ABI, verified on-device via `FBIOGET_*SCREENINFO`, `MXCFB_GET_PANEL_INFO_MTK`, and `EVIOCGABS`.
- Waveform numbers and `mxcfb_update_data_mtk` structure layout cross-checked against [FBInk](https://github.com/NiLuJe/FBInk) / [KOReader](https://github.com/koreader/koreader) `mxcfb_kindle_h.lua`.
