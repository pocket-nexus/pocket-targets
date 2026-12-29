# m5_bsp_cores3

Board support for the M5Stack CoreS3 (K128), CoreS3 SE and CoreS3 Lite: power,
display, touch and the 5 V of the ports. The three boards share these chips. The
component has no PocketJS dependency. `REQUIRED_IDF_TARGETS esp32s3`, ESP-IDF
`>=6.0,<6.3`.

**It has been compiled, not run on a board.**

| Header | Function |
| --- | --- |
| `m5_cores3/board.h` | Pin map; `m5_cores3_power_init` (I2C bus, AXP2101 rails, AW9523B); `m5_cores3_backlight_set`; `m5_cores3_set_ext_output` (5 V of the ports and the M5-Bus) |
| `m5_cores3/display.h` | ILI9342C or ILI9342E on SPI2 (`esp_lcd` IO and panel handles), told apart by reading back registers DDh and CBh; clear |
| `m5_cores3/touch.h` | FT6336, first contact, polled |

`m5_cores3_power_init` runs first. The 5 V are off after it. Switching them on
charges the rail with short pulses first, because a weak USB supply would
otherwise sag until the PMIC powers the board off; it is refused without a
battery while 5 V arrive from outside.

## Sources

| Repository | Files | Used for |
| --- | --- | --- |
| [m5stack/M5GFX](https://github.com/m5stack/M5GFX), master of 2026-12-29 | `src/M5GFX.cpp`, `src/board_detect/m5/{pmic_ops.hpp,board_registry.inl,generated/esp32s3_board_data.hpp}`, `src/lgfx/v1/panel/Panel_ILI9342.hpp`, `src/lgfx/v1/touch/Touch_FT5x06.inl` | Pins, power-up order, backlight, panel variants and init sequences, touch registers |
| [m5stack/M5Unified](https://github.com/m5stack/M5Unified), master of 2026-12-29 | `src/utility/Power_Class.inl` | AXP2101 settings, 5 V output |

The code from M5Stack is MIT, that from LovyanGFX FreeBSD (BSD-2-Clause),
`panel_ili9342.c` follows ESP-IDF's ST7789 driver (Apache-2.0).

## Not included

Camera, microphones, speaker, IMU, RTC, proximity sensor, microSD and battery
level.
