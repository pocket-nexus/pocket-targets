# @pocket-nexus/boards

Standalone board support packages (BSPs), prebuilt generic runtimes, and zero-SDK repacking/flashing adapters for PocketJS hardware targets.

**Application developers install `@pocket-nexus/boards`, import a board target into `pocket.host.config.ts`, and run `pocket pack --deploy` without installing ESP-IDF, Rust, or board SDKs.**

## Supported boards

| Board | Chip / Display | Export | Contract |
| --- | --- | --- | --- |
| **M5Stack Tab5** | ESP32-P4, 1280×720 MIPI-DSI (640×360 @ 2×), dual-core PPA, 5-point GT911 touch | `@pocket-nexus/boards/m5stack-tab5` | `boards/m5stack-tab5/pocket.host.json` |

## Use in an application

```ts
// pocket.host.config.ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackTab5 } from "@pocket-nexus/boards/m5stack-tab5";

export default defineHostConfig({
  hosts: ["psp", m5stackTab5],
  app: {
    id: "dev.example.tab5.hello",
    title: "Tab5 Hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "tab5-hello",
    framework: "solid",
    viewport: { logical: [640, 360], presentation: "native" },
    features: ["input.touch", "text.glyphs.baked"],
  },
});
```

```sh
# Check and compile against M5Stack Tab5
pocket +m5stack-tab5 check

# Pack a flashable 0x0 merged firmware image (auto-downloads & caches the Tab5 generic runtime)
pocket +m5stack-tab5 pack --out dist/tab5-hello.bin

# First-time flash (writes bootloader, partition table, runtime and pocket_app; preserves nvs)
pocket +m5stack-tab5 pack --deploy -- --port /dev/cu.usbmodem1101

# Fast iteration flash (writes only the pocket_app XIP partition; 1-3 seconds)
pocket +m5stack-tab5 pack --deploy -- --app-only --port /dev/cu.usbmodem1101
```

## How XIP partition repacking works

The generic Tab5 firmware links PocketJS's `platforms/esp-idf` components (`pocket_runtime`, `pocket_guest_quickjs`, `pocket_render_esp_ppa`, `pocket_display_esp_dpi`, `pocket_runner`) and mounts the `pocket_app` data partition (`0x410000`, 8 MiB) via `esp_partition_mmap`.

`pocket pack` wraps the compiled `.pkb` bundle with a 64-byte `PKBS` slot header (64-byte aligned payload + FNV-1a64 integrity check) and merges it with the prebuilt bootloader, partition table and factory firmware in pure TypeScript (`kit/esp32/repack.ts`, Web-platform APIs only).

## Build the Tab5 generic runtime from source

Requires ESP-IDF 6.0+ (`source $IDF_PATH/export.sh`), Rust with `riscv32imafc-unknown-none-elf`, and a PocketJS checkout (`POCKETJS_ROOT`):

```sh
POCKETJS_ROOT=/path/to/pocketjs \
  pocket build --config boards/m5stack-tab5/pocket.host.config.ts \
  --generic --out dist/m5stack-tab5
```

Then test packing against the local runtime without publishing a release:

```sh
pocket +m5stack-tab5 pack --runtime dist/m5stack-tab5/runtime --out dist/app.bin
```

## Add your own board (in this repo or your own package)

Any third-party repository can define a board with `createEsp32Board()` from `@pocket-nexus/boards/kit/esp32` (or `defineHostTarget()` from `@pocketjs/framework/host-config`) and publish its own `pocket-runtime-release/1` release via `prepareRuntimeRelease()` from `@pocketjs/framework/runtime-release`.
