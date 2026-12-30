# PaperS3 Hello

Minimal example for [`@pocketjs/targets/m5stack-papers3`](../../targets/m5stack-papers3/)
demonstrating:

- Pure-C streaming E-Ink animation (bouncing ball + live `scans/s` readout)
- GT911 touch input (tap counter)
- 16-level grayscale rendering (`m5stack.papers3.epaper` `fullRefresh`, `clean`, and `1bpp` / `4bpp` mode switching)
- Standard board drivers via `useDriver()`: `std.battery`, `std.imu` (on-demand 4 Hz), and `std.tone` (onboard buzzer)

## Build & flash

```bash
pocket build \
  --config examples/papers3-hello/pocket.host.config.ts \
  --out .pocket-build/papers3-hello \
  --deploy -- --port /dev/cu.usbmodem1101
```
