# m5_bsp_papers3

Standalone pure-C ESP-IDF board support component for the **M5Stack PaperS3**
(ESP32-S3R8, 8 MB Octal PSRAM, 16 MB QIO Flash, 4.7" 960×540 parallel ED047TC1
E-Ink display, GT911 capacitive touch, microSD slot, BMI270 6-axis IMU, BM8563
RTC, battery voltage ADC, and passive buzzer). Does not depend on PocketJS or
M5GFX/C++.

## Hardware pinout

| Peripheral | Interface | Pins / Address |
| --- | --- | --- |
| 4.7" E-Ink panel (ED047TC1, 960×540) | 8-bit parallel `esp_lcd_i80` (16 MHz) | D0–D7: GPIO 6, 14, 7, 12, 9, 11, 8, 10; PWR 46, SPH 13, SPV 17, OE 45, LE 15, CL 16, CKV 18 |
| GT911 capacitive touch | I²C (`i2c_master`) | SDA GPIO 41, SCL GPIO 42, INT GPIO 48, addr `0x14` / `0x5D` |
| BMI270 6-axis IMU | I²C (`i2c_master`) | SDA GPIO 41, SCL GPIO 42, addr `0x68` |
| BM8563 RTC | I²C (`i2c_master`) | SDA GPIO 41, SCL GPIO 42, addr `0x51` |
| microSD card slot | SPI (`SPI2_HOST`, FATFS `/sdcard`) | SCK GPIO 39, MISO GPIO 40, MOSI GPIO 38, CS GPIO 47 |
| Battery voltage monitor | ADC (`ADC1_CH2`, 2:1 divider) | GPIO 3 |
| Passive buzzer | LEDC PWM | GPIO 21 |

## API (`m5_papers3/bsp.h`)

- `m5_papers3_init()` / `m5_papers3_touch_read()` — initializes the streaming
  EPD scanner, shared internal I²C bus, and direct I²C GT911 polling (with
  rotation mapping).
- `m5_papers3_epd_*()` — non-blocking 4-bit grayscale rectangle upload to the
  Core 0 streaming scanner (~40 scans/s in 1bpp fast mode with idle-row
  skipping), 16-level grayscale full refresh, ghosting clean, and live scan
  statistics.
- `m5_papers3_sdcard_init()` / `m5_papers3_sdcard_mounted()` — mounts FATFS at
  `/sdcard`.
- `m5_papers3_imu_init()` / `m5_papers3_imu_read()` — BMI270 accelerometer (±4 g)
  and gyroscope (±2000 dps).
- `m5_papers3_rtc_init()` / `m5_papers3_rtc_get()` / `m5_papers3_rtc_set()` —
  BM8563 date/time access with input range validation.
- `m5_papers3_battery_init()` / `m5_papers3_battery_read_mv()` /
  `m5_papers3_battery_percent()` — calibrated battery voltage and percentage.
- `m5_papers3_buzzer_init()` / `m5_papers3_buzzer_beep()` /
  `m5_papers3_buzzer_stop()` — non-blocking LEDC PWM passive buzzer driver on GPIO 21.

## Upstream sources & licenses

| Source | Revision | Files used | License |
| --- | --- | --- | --- |
| [`lovyan03/LovyanGFX`](https://github.com/lovyan03/LovyanGFX) / [`m5stack/M5GFX`](https://github.com/m5stack/M5GFX) | `Bus_EPD.inl`, `Panel_EPD.inl`, `m5papers3.json` | Pinout, i80 timing, and per-pixel waveform LUTs in `src/epd.c` | BSD-2-Clause / FreeBSD (`licenses/LovyanGFX-FreeBSD.txt`) |
| [`lbuque/BMI270_BMM150_Sensor`](https://github.com/lbuque/BMI270_BMM150_Sensor) | tag `0.1.2`, commit `ae8bc480bca638d3458e65d5e9a4fff4270c1430` | `src/bmi270.c`, `src/bmi270.h` (adapted from `m5_bsp_sticks3`) | MIT (`licenses/BMI270_BMM150_Sensor-MIT.txt`) |
| Bosch BMI270 SensorAPI | tag `v2.113.0`, commit `41129fcfe39c583ee5462d79195741945d51c1fe` | `src/bmi270_config.c`, init sequence in `src/bmi270.c` | BSD-3-Clause (`licenses/Bosch-BMI270-SensorAPI-BSD-3-Clause.txt`) |
| Remaining files | — | `board.c`, `sdcard.c`, `sensors.c`, `buzzer.c`, `bsp.h` | MIT |
