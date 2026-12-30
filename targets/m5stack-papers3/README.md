# M5Stack PaperS3 (`@pocketjs/targets/m5stack-papers3`)

Composable pure-C ESP-IDF board target for the **M5Stack PaperS3**
(ESP32-S3R8, 8 MB Octal PSRAM, 16 MB QIO Flash, 4.7" 540×960 portrait parallel
ED047TC1 E-Ink display driven over 16 MHz `esp_lcd_i80` at ~40 scans/s, GT911
capacitive touch, BMI270 6-axis IMU, BM8563 RTC, microSD slot, battery voltage
ADC, and passive buzzer).

## Drivers provided by the base target

- `std.battery` — calibrated battery voltage (`voltageMv`) and percentage (`level`) via GPIO 3 (`ADC1_CH2`, 2:1 divider), plus `low` event below 15%.
- `std.imu` — BMI270 6-axis accelerometer (`accel` in g) and gyroscope (`gyro` in dps); sampling is off by default (`rate = 0`) until `imu.setRate(hz)` is called.
- `std.tone` — onboard passive buzzer on GPIO 21 (non-blocking LEDC PWM: `play`, `stop`, `setVolume`).
- `epaper` (`m5stack.papers3.epaper`, imported from `@pocketjs/targets/m5stack-papers3`) — E-Ink panel controls (`fullRefresh()`, `clean()`, `setMode(0 | 1)`) and live scan metrics (`mode`, `scanRate`, `scanUs`).

Optional modules such as `espIdfWifi` (`std.wifi`) and `espIdfPeer` (`std.peer`)
can be added via `m5stackPaperS3.compose({ modules: [...] })`.

## Build & flash

See [`examples/papers3-hello/`](../../examples/papers3-hello/) for a minimal
application using `useDriver()` on this board.

```bash
pocket build \
  --config examples/papers3-hello/pocket.host.config.ts \
  --out .pocket-build/papers3-hello \
  --deploy -- --port /dev/cu.usbmodem1101
```
