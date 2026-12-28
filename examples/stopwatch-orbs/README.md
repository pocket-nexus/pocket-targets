# stopwatch-orbs

The nine states of [thinking-orbs](https://libraries.dev/orbs) on the M5Stack
StopWatch (ESP32-S3, 466x466 round AMOLED), in JS mode: Working, Searching,
Solving, Listening, Connecting, Weaving, Composing, Breathing, Shaping.

## Controls

| Input | Effect |
| --- | --- |
| Finger on the rim (180 px or more from the center) | Turns the dial of nine markers; the marker nearest to the finger is the state |
| Key A / key B | Previous / next state, also while a finger is on the orb |
| Finger on the orb | The marks gather in a halo of 54 px radius around the fingertip |

A touch keeps the job it started with until it lifts, so a drag from the orb
to the rim does not switch.

## Files

| File | Contents |
| --- | --- |
| `orbs.ts` | Geometry of the nine states, from the engine and the 64 px presets of thinking-orbs 0.3.2 |
| `ink.ts` | The atlas: 130 discs (13 radii, 10 shades) and 160 strokes (32 directions, 5 shades), 14x14 px each |
| `touch-field.ts` | The halo and the entrance of a state |
| `dial.ts` | The markers and which one a finger selects |
| `keys/` | Native module: keys A and B as `LEFT` and `RIGHT` |
| `bench.tsx` | Each state for five seconds; `pocket_prof` logs one line per second |

An orb is one `<Points>` node: a frame fills one buffer and calls `setPoints`
once. `@pocketjs/framework/points` is newer than PocketJS 0.18.0, so set
`POCKETJS_ROOT` to a checkout that has it.

```sh
pocket build                                   # the app
pocket build --config bench.host.config.ts     # frame-cost bench
```

## Differences from upstream

- Positions are whole pixels.
- Marks are drawn in one color, so overlapping marks add up where upstream's
  grays cover each other. `breathing` halves its opacity to make up for it.
- An edge of `connecting` is a row of 11 px strokes. While a finger bends the
  orb, the strokes move but do not turn.
- The pull acts on the orb. Upstream bends the mouse cursor toward the orb,
  and a touch screen has no cursor.

`orbs.ts` derives from thinking-orbs, MIT, Copyright (c) 2026 Jakub Antalik;
the licence is in `licenses/thinking-orbs-MIT.txt`.

[Reproduce the measured PocketJS build](../stopwatch-orb/pocketjs-0.18-measured/)
