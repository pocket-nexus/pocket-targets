# Garmin nüvi 250

PocketJS on the **Garmin nüvi 250** car navigator (2007), as a program that the
device's own firmware starts from its Tools menu.

| Import | Export | Host ID | Logical viewport | Presentation | Modes |
| --- | --- | --- | --- | --- | --- |
| `@pocketjs/targets/garmin-nuvi250` | `garminNuvi250` | `garmin-nuvi250` | 320×240 | `native` | aot only |

**The stock firmware cannot start programs.** The device needs firmware 5.10
for hardware ID 0660 with the patch `apps` of
[nuvi-kit](https://github.com/vuksavic/nuvi-kit), which reports itself as
version 5.99. Its README describes the patch and its risks. The addresses in
`host/host.c` belong to that firmware; another model or version needs its own
addresses.

## Status

Measured on a nüvi 250 on 2026-12-26 with the [examples](#examples) and
PocketJS 0.18.0, loaded into RAM over USB except for the deploy test:

- Programs of 1.0 MB to 1.2 MB, 30 frames per second.
- 16 ms to 17 ms for a frame that redraws, 4 ms to 12 ms for a frame that
  changes nothing: the layout runs in every frame.
- Clock, GPS state, satellites, backlight, tap, a finger that slides off a
  button, and `app.close` work. The touches came from a test build that writes
  into the queue that the touch panel fills.
- `--deploy` to the internal storage and to the SD card, the entries in the
  Tools menu, a start from there, and the return to the menu work. The longest
  run was 68 seconds.

Not tested yet: a finger on the panel, GPS position and speed, and longer
sessions.

## Build and deploy

Prerequisites, besides those of
[every build](../../README.md#prerequisites): `clang`, `ld.lld` and
`llvm-objcopy` on `PATH`, and the sources of Rust's core library, which has no
built version for `armv5te-none-eabi`:

```sh
rustup component add rust-src --toolchain <channel in PocketJS's rust-toolchain.toml>
```

```ts
// pocket.host.config.ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { garminNuvi250 } from "@pocketjs/targets/garmin-nuvi250";

export default defineHostConfig({
  host: garminNuvi250,
  app: {
    id: "com.example.nuvi.hello",
    title: "nuvi hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "nuvi-hello",
    framework: "solid",
    viewport: { fixed: { logical: [320, 240], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 30,
    aot: true,
    model: "compiled",
  },
});
```

```sh
bunx pocket build                          # dist/runtime/application/nuvi-hello.bin
bunx pocket build --deploy -- --dry-run    # prints the copy
bunx pocket build --deploy                 # device in storage mode, or its SD card in a reader
```

The deploy copies the program to `Garmin/Apps/` on the only mounted volume that
has a `Garmin` directory, and replaces a program of the same name there;
`--mount <dir>` names another volume. A device with a map card shows two such
volumes, so it needs `--mount`. The Tools menu
lists the programs behind its down arrow, named after the file. It shows at
most 16 programs and cuts a name after 19 characters.

For development, nuvi-kit's `nuvitool.py --app nuvi-hello.bin 60` runs the
program from RAM over USB for at most 60 seconds, without writing to the
storage.

## Examples

| Example | Shows |
| --- | --- |
| [`nuvi250-dashboard`](../../examples/nuvi250-dashboard/) | Every device value, and the backlight request |
| [`nuvi250-trip`](../../examples/nuvi250-trip/) | A trip computer: a task that samples the GPS speed once per second |
| [`nuvi250-lights`](../../examples/nuvi250-lights/) | The game Lights Out: a keyed list of 25 buttons |

## Device values and requests

The host fills the fields that the application's `device.ts` declares, before
each frame. Declare them as `i32` or another number type, or as `boolean`:

| Field | Value |
| --- | --- |
| `clock_year`, `clock_month`, `clock_day`, `clock_hour`, `clock_minute`, `clock_second` | Local time, as the device's menus show it |
| `clock_uptime` | Seconds since the device started |
| `gps_fix` | The position is known |
| `gps_speed` | km/h, 0 without a position |
| `gps_satellites` | Satellites with a signal |
| `backlight_level` | Percent |

The application queues requests as strings in `requests`:

| Request | Effect |
| --- | --- |
| `app.close` | Ends the program and returns to the menus |
| `backlight.setLevel <0..100>` | Sets the backlight until the menus change it |

**An application must offer a way to close itself**: the device has no key for
it, and the menus wait while a program runs. The build fails if `device.ts`
has no `requests`.

```ts
// device.ts
import { push, type i32 } from "@pocketjs/framework/solid/std";

export let clock_hour: i32 = 0;
export let requests: string[] = [];

export function request(text: string): void {
  push(requests, text);
}
```

## How it works

- `host/src/lib.rs` runs the MicroTS output and draws with PocketJS's software
  renderer into the firmware's back buffer. Each of the two screen buffers
  takes the regions that differ from the picture it still holds.
- `host/host.c` calls the firmware for time, GPS, backlight, touches and the
  buffer swap, about 30 times a second.
- `host/float.c` holds the float routines that the compiler calls: the
  processor has no floating-point unit.
- A program has 3 MB for code, heap and stack. `host/link.ld` fails the link
  when less than 1 MB of it is left for heap and stack.
- A Rust panic, also one for a full heap, ends the program. `app()` returns
  minus the source line, which `nuvitool.py --app` prints.
