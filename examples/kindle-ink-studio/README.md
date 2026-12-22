# Ink Atelier (`kindle-ink-studio`)

An E-Ink-native PocketJS interactive studio for the **Amazon Kindle Paperwhite 5**
(11th Gen, MT8110, 6.8" 1236×1648 300 PPI Carta 1200, rendered at 618×824 @2x).

It composes `@pocketjs/targets/kindle-kpw5` (`kindleKpw5` + `kindleKpw5Peripherals`)
with a custom native pixel module (`native/ink_canvas.c`) updated in-place via
`pocket_runtime_update_texture`.

## Modes

1. **01 · Ink Life (Cellular Automata & Wet-Ink Trails)**
   - 64×64 Conway's Game of Life with 4-level drying-ink persistence trails.
   - Direct touch cell painting, adjustable 1/3/6 Hz E-Ink cadence, and iconic presets
     (Gosper Glider Gun, Pulsar, Acorn, Soup).
2. **02 · Desk Clock (Bistable Paper Clock & Pomodoro)**
   - Minimalist Braun/Swiss analog dial + digital wall clock updating only on minute/arc changes.
   - 25m / 15m / 5m Pomodoro focus timer, **Clean Desk** display mode, and swipeable aphorisms.
3. **03 · E-Ink Lab (Waveform, Dithering & Frontlight Sandbox)**
   - 16-level calibrated grayscale ramp, smooth gradient, 3D shaded sphere, woodblock wave,
     300 PPI line-pair grating, and optical moire specimen.
   - Live switches for **Dithering** (`NONE`, `BAYER 4×4`, `ATKINSON`), **EPDC Waveform**
     (`AUTO`, `A2`, `DU`, `GLR16`, `GC16`), **MTK Hardware Swipe**, **Eclipse Dark Mode**,
     **Dual-Tone Cold + Warm Frontlight** (`fp9966`), and live KPW5 hardware telemetry.

## Inspecting refreshes

`--eink-log` prints one line per panel update with its time in milliseconds,
reason, waveform, mode, rectangle and number of changed pixels:

```sh
ssh kindle /mnt/us/pocketjs/ink-atelier/ink-atelier.sh --eink-log
```

The refresh rules are described in the
[repository README](../../README.md#kindle-e-ink-refresh).

## Build and deploy

```sh
bun run check
bun run build
bun run deploy
```

Deploy uploads the binary and installs a Kindle Library Scriptlet entry
(`/mnt/us/documents/InkAtelier.sh` with `cover.png`) so the app appears
directly in the Kindle Library. Pass `--no-library` to skip it, or `--kual`
to also install a KUAL launcher under `/mnt/us/extensions/pocketjs-ink-atelier/`:

```sh
pocket build --deploy -- --host kindle --kual
```
