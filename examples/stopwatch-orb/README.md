# StopWatch orb example

A sphere of 200 dots for the [M5Stack StopWatch](../../targets/m5stack-stopwatch/)
(466×466). It turns, a scan meridian passes over it, and the dots near a finger
are pulled toward it. The application is TypeScript; it has no native module.

The dots are the points of one node. `orb.ts` writes a position and an atlas
cell per dot into an `Int32Array`, and one `setPoints` call per frame hands the
array to the engine, which draws it as one glyph run.

**It needs a PocketJS with `@pocketjs/framework/points`**, which 0.18.0 does not
have. Set `POCKETJS_ROOT` to a checkout that does:

```sh
export POCKETJS_ROOT=<PocketJS checkout>
pocket check
pocket build                                  # dist/runtime/stopwatch-orb.bin
pocket build --deploy -- --port <serial-dev>
```

## Frame cost

`bench.host.config.ts` builds `bench.tsx`, which mounts orbs of 0 to 300 dots in
turn, measures each for 8 s and repeats. The `bench/orb_bench_log` component
writes the results to the serial log beside the `pocket_prof` lines.

```sh
pocket build --config bench.host.config.ts --deploy -- --port <serial-dev>
```

Measured on a StopWatch (ESP32-S3, 240 MHz, JS mode, 60 Hz, PocketJS 0.18.0
with the points change). "Node per dot" is the same sphere with an `Image` node
for each dot, positioned with `setProp`:

| Dots | Node per dot | Points | Frame work, node per dot | Frame work, points |
| ---: | ---: | ---: | ---: | ---: |
| 50 | 30.0 fps | 42.1 fps | 22 ms | 16 ms |
| 102 | 28.3 fps | 30.0 fps | 32 ms | 18 ms |
| 200 | 17.7 fps | 30.0 fps | 49 ms | 24 ms |
| 302 | 12.2 fps | 30.0 fps | 67 ms | 30 ms |
| 200, finger | 15.1 fps | 30.0 fps | 51 ms | 26 ms |

Presents are locked to the panel's 60 Hz, so frame work between 16.7 ms and
33.3 ms gives 30 fps. At 200 dots the largest shares are rasterizing (9.5 ms)
and `update` in QuickJS (8.3 ms); `setPoints` takes 0.9 ms.

The sphere follows `frameGlobe` of
[thinking-orbs](https://github.com/Jakubantalik/Libraries.dev) (MIT, Copyright
(c) 2026 Jakub Antalik).

[Reproduce the measured PocketJS build](pocketjs-0.18-measured/)
