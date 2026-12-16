# pocket-targets (`@pocketjs/targets`)

Composable hardware targets, board BSP components, dual-mode (JS / MicroTS AOT)
host kits, and cross-build-system autolink adapters for
[PocketJS](https://github.com/pocket-nexus/pocketjs).

Instead of assuming one monolithic prebuilt runtime per board, `@pocketjs/targets`
distributes **composable building blocks** (board BSPs, host runtime kits,
optional peripheral bridges, and build-system adapters) as a single npm package
so downstream firmware repositories keep UI code and only their own custom
native plugins.

## Architecture

1. **Unified package distribution (`package.json` / `bun.lock`)**: board BSP C
   sources, Rust AOT crates, Kconfig/SCons/CMake/Devicetree integration files,
   and TypeScript definitions ship and version-lock together without git
   submodules or per-SDK package registries.
2. **Platform-agnostic native module composition (`core/`)**: every BSP,
   peripheral bridge, or app-local native plugin declares a `PocketNativeModule`
   with dependency ordering (`depends`), contributed host capabilities
   (`capabilities`), lifecycle hooks (`init`, `onAppStart`, `onGuestReady`,
   `beforeFrame`, `beforePresent`, `afterFrame`, `onRequest`, `buttons`),
   device-bridge schemas (`bridge`), and build-system mount points (`espIdf`,
   `sifli`, `cmake`, `zephyr`, `cargo`).
3. **Thin SDK adapters (`kits/`)**: translate the resolved module DAG into
   native build-system glue without replacing the underlying SDK toolchain:
   - **Managed Prebuild (`pocket build` / `pocket build --deploy`)**: generates
     a staging project under `.pocket-build/` (including an auto-generated
     MicroTS AOT Cargo workspace on ESP-IDF or SCons project on SiFli) and
     invokes native `idf.py` / `scons` + `esptool` / `sftool`.
   - **Bare Native Engineering (`pocket-targets-sync`)**: writes
     `autolink.cmake` / `autolink_scons.py` / `pocket_modules_gen.{h,c}` /
     merged Kconfig so existing `idf.py`, `scons`, `west`, `cmake`, or `cargo`
     projects include `@pocketjs/targets` with one line.

## Supported Targets

| Target | Import | SDK / Build | SoC | Display | Modes | Optional Peripheral Module |
| --- | --- | --- | --- | --- | --- | --- |
| M5Stack Tab5 | `@pocketjs/targets/m5stack-tab5` | ESP-IDF (CMake) | ESP32-P4 | 5" 720×1280 MIPI-DSI (640×360 @2x landscape), touch | JS, AOT | `m5stackTab5Peripherals` |
| M5Stack StopWatch (C152) | `@pocketjs/targets/m5stack-stopwatch` | ESP-IDF (CMake) | ESP32-S3 | 1.75" 466×466 round AMOLED (TE-synced), touch | JS, AOT | — |
| M5Stack StickS3 (K150) | `@pocketjs/targets/m5stack-sticks3` | ESP-IDF (CMake) | ESP32-S3 | 1.14" 135×240 IPS | JS, AOT | `m5stackStickS3Peripherals` |
| M5Stack CoreP4X (C157) | `@pocketjs/targets/m5stack-corep4x` | ESP-IDF (CMake) | ESP32-P4 rev 3 | 2.64" 480×480 MIPI-DSI (dual-FB), touch | JS, AOT | — |
| M5Stack AtomS3 / AtomS3R | `@pocketjs/targets/m5stack-atoms3` | ESP-IDF (CMake) | ESP32-S3 (no PSRAM) | 0.85" 128×128 IPS | AOT | `m5stackAtomS3Peripherals` |
| SiFli SF32LB57 MosaicoX | `@pocketjs/targets/sifli-sf32lb57-mosaicox` | SiFli SDK (SCons) | SF32LB57 | 480×480 CO5300 AMOLED (EPIC), CST9220 touch | JS | — |

## Usage

### 1. Managed Prebuild (`pocket build`)

Pure UI app or board-peripheral app (zero CMake, partitions, `main.c`, or AOT
crate boilerplate in your firmware repository):

```ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackStickS3, m5stackStickS3Peripherals } from "@pocketjs/targets/m5stack-sticks3";

export default defineHostConfig({
  host: m5stackStickS3.compose({
    mode: "aot", // or "js"
    modules: [m5stackStickS3Peripherals],
  }),
  app: {
    id: "com.example.sticks3.app",
    title: "StickS3 App",
    version: "0.1.0",
    entry: "main.tsx",
    output: "sticks3-app",
    framework: "solid",
    viewport: { fixed: { logical: [135, 240], presentation: "native" } },
    features: ["input.buttons", "text.glyphs.baked"],
    tickHz: 30,
    aot: true,
    model: "compiled",
  },
});
```

Compose your own product-local native C plugin (such as a custom Wi-Fi portal,
audio codec, or sensor service) directly alongside a board target:

```ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "@pocketjs/targets/core";
import { m5stackStopwatch, m5stackStopwatchHost } from "@pocketjs/targets/m5stack-stopwatch";

const badgePlugin = defineNativeModule({
  id: "stopwatch-badge",
  root: import.meta.dir,
  depends: [m5stackStopwatchHost],
  espIdf: {
    components: ["./native/badge"],
    requires: ["badge"],
    idfDependencies: { "espressif/esp_jpeg": "1.3.2" },
  },
  hooks: {
    headers: ["badge_plugin.h"],
    init: "badge_plugin_init",
    onAppStart: "badge_plugin_set_app",
    beforeFrame: "badge_plugin_before_frame",
    onRequest: "badge_plugin_on_request",
  },
  bridge: {
    fields: ["badgeSlots", "badgeActive", "apSsid", "apMessage"],
    events: [{ event: "badgeClosed", field: "badgeClosed", op: "increment" }],
  },
});

export default defineHostConfig({
  host: m5stackStopwatch.compose({ mode: "aot", modules: [badgePlugin] }),
  app: { /* ... */ },
});
```

Build and flash:

```sh
pocket build --deploy -- --port /dev/cu.usbmodem...
```

### 2. Bare Native Engineering (`pocket-targets-sync`)

If an existing `idf.py`, `scons`, `west`, `cmake`, or `cargo` project owns its
top-level build entry, generate autolink manifests instead:

```sh
bunx pocket-targets-sync --config pocket.host.config.ts --out .pocket-build/autolink
```

Include `.pocket-build/autolink/autolink.cmake` (or `autolink_scons.py`) in your
native project and continue running `idf.py`, `scons`, or `west` directly.

## Development

```sh
bun test
bun run typecheck
```

## License

MIT. Board support files derived from M5Stack, Espressif, and Bosch Sensortec
retain their original SPDX headers and licenses under each board's `bsp/` directory.
