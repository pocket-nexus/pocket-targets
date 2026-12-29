# @pocketjs/targets

**English** · [简体中文](./README.zh-CN.md)

**Run a [PocketJS](https://github.com/pocket-nexus/pocketjs) application on a
real board.** `@pocketjs/targets` packages everything between a PocketJS app
and a flashable firmware image: board support packages (BSPs), the firmware
host that runs the app in **JS (QuickJS)** or **AOT (MicroTS → Rust)** mode,
optional peripheral modules, and adapters that drive the vendor SDK
(`idf.py`, `scons`) and flasher (`esptool`, `sftool`, `upgcmd`).

You import a board target into `pocket.host.config.ts`; `pocket build --deploy`
generates the native project, compiles it with the vendor SDK and flashes the
board. Your repository keeps the UI code and, when it needs them, its own
native plugins: no forked SDK project, no copied `main.c`, partition table or
AOT crate.

[![npm](https://img.shields.io/npm/v/%40pocketjs%2Ftargets?label=%40pocketjs%2Ftargets)](https://www.npmjs.com/package/@pocketjs/targets)
[![CI](https://github.com/pocket-nexus/pocket-targets/actions/workflows/ci.yml/badge.svg)](https://github.com/pocket-nexus/pocket-targets/actions/workflows/ci.yml)
[![PocketJS](https://img.shields.io/badge/%40pocketjs%2Fframework-%E2%89%A50.18-34d399)](https://github.com/pocket-nexus/pocketjs)
[![license: MIT](https://img.shields.io/badge/license-MIT-blue)](./LICENSE)

## Supported boards

| Board | SoC | Display | Input reaching the app | JS | AOT | SDK |
| --- | --- | --- | --- | :-: | :-: | --- |
| [M5Stack Tab5](./targets/m5stack-tab5/) | ESP32-P4 | 5" 720×1280 MIPI-DSI, drawn as 640×360 landscape at 2× | Touch | ✅ default | ✅ | ESP-IDF |
| [M5Stack CoreP4X (C157)](./targets/m5stack-corep4x/) | ESP32-P4 rev 3 | 2.64" 480×480 MIPI-DSI, double-buffered | Touch | ✅ default | ✅ | ESP-IDF |
| [M5Stack StopWatch (C152)](./targets/m5stack-stopwatch/) | ESP32-S3 | 1.75" 466×466 round AMOLED, TE-synced | Touch | ✅ default | ✅ | ESP-IDF |
| [M5Stack StickS3 (K150)](./targets/m5stack-sticks3/) | ESP32-S3 + 8 MB PSRAM | 1.14" 135×240 IPS | Front and side keys (with peripherals module) | ✅ default | ✅ | ESP-IDF |
| [M5Stack CoreS3, CoreS3 SE, CoreS3 Lite](./targets/m5stack-cores3/) | ESP32-S3 + 8 MB PSRAM | 2" 320×240 IPS | Touch | ✅ default | ✅ | ESP-IDF |
| [M5Stack AtomS3R](./targets/m5stack-atoms3r/) | ESP32-S3 + 8 MB PSRAM | 0.85" 128×128 IPS | Screen button | ✅ default | ✅ | ESP-IDF |
| [M5Stack PaperMono (C153, C153-Lite)](./targets/m5stack-papermono/) | ESP32-S3R8 | 3.97" 480×800 e-paper (SSD1677), 16 tones at about 47 scans a second or 1 bpp differential updates, software-rendered | Touch, KEY1, KEY2 | ✅ default ([needs a PocketJS checkout](./targets/m5stack-papermono/README.md#build-and-flash)) | ✅ (the same) | ESP-IDF |
| [Sugarat Round Badge](./targets/sugarat-esp32s3-round/) (SDGOODS ESP32-S3) | ESP32-S3R8 | 1.85" 360×360 round ST77916 QSPI LCD, TE-synced | Touch, key (as driver `key`) | ✅ default | ✅ | ESP-IDF |
| [M5Stack AtomS3 / AtomS3R](./targets/m5stack-atoms3/) | ESP32-S3, PSRAM unused | 0.85" 128×128 IPS | Screen button (with peripherals module) | — | ✅ only | ESP-IDF |
| [SiFli SF32LB57 MosaicoX](./targets/sifli-sf32lb57-mosaicox/) | SF32LB57 | 480×480 AMOLED, EPIC GPU | Touch, KEY1 | ✅ only | — | SiFli SDK (SCons) |
| [SiFli SF32LB57 e-paper](./targets/sifli-sf32lb57-epd-gyd7n6/) | SF32LB57 | 4.7" 684×1216 E0470A03 E-Ink, 16 grays, scanned at 85 Hz, drawn as 342×608 at 2×, software-rendered | Touch, KEY1, frontlight, speaker | ✅ only ([needs a PocketJS checkout](./targets/sifli-sf32lb57-epd-gyd7n6/README.md#build-and-flash)) | — | SiFli SDK (SCons) |
| [ArtInChip D125CxR-DEMO-V1.0](./targets/aic-d125-demo132/) | D125EDS | 7" 1024×600 MIPI-DSI (`ek79007ad`), drawn as 512×300 at 2×, GE2D GPU | 5-point touch (GT911) | ✅ only | — | Luban-Lite (SCons) |
| [Amazon Kindle Paperwhite 5](./targets/kindle-kpw5/) | MediaTek MT8110 | 6.8" 1236×1648 300 PPI Carta 1200 E-Ink (`hwtcon_v2`), drawn as 618×824 at 2× | 5-point touch (`pt_mt`), power key | ✅ only | — | Kindle Linux (Zig CC + Cargo) |
| [PocketBook e-readers](./targets/pocketbook/) | ARM Linux, glibc 2.23 | E-Ink through the firmware's inkview library, drawn as 480×272 at 2×, centered and scaled down to fit | Touch, keys | ✅ only | — | inkview (cargo-zigbuild) |
| [M5Stack CardputerZero, HDMI](./targets/m5stack-cardputer-zero/) | RP3A0 (Raspberry Pi CM0) | 720×1280 HDMI touch panel, drawn as 360×640 at 2×, GLES 2 on KMS | 5-point touch (USB) | ✅ only | — | Raspberry Pi OS (cargo-zigbuild, SSH) |
| [Garmin nüvi 250](./targets/garmin-nuvi250/) | ARM926 (ARMv5TE) | 3.5" 320×240 LCD, software-rendered | Touch | — | ✅ only | A program of the patched stock firmware (Cargo + clang) |
| [TrimUI Brick](./targets/trimui-brick/) | Allwinner A133P | 1024×768 panel, drawn as 512×384 at 2×, GLES 2 through SDL2 | Buttons | ✅ default | ✅ | NextUI (cargo-zigbuild, adb) |

**One AtomS3 image runs on both the AtomS3 and the AtomS3R**: the BSP reads the
chip package from eFuse at boot and selects that board's pins and chips. The
AtomS3 target is AOT-only because the QuickJS guest does not fit in internal
RAM. The AtomS3R has a target of its own that uses its PSRAM and runs JS.
The CoreS3 and AtomS3R targets have not run on a board yet.

<details>
<summary><b>Import paths, host IDs and optional modules</b></summary>

| Board | Import from | Target export | Host ID (`--target`) | Logical viewport | Optional modules |
| --- | --- | --- | --- | --- | --- |
| Tab5 | `@pocketjs/targets/m5stack-tab5` | `m5stackTab5` | `m5stack-tab5` | 640×360, density 2 | `m5stackTab5Peripherals` |
| CoreP4X | `@pocketjs/targets/m5stack-corep4x` | `m5stackCoreP4X` | `m5stack-corep4x` | 480×480 | — |
| PaperMono | `@pocketjs/targets/m5stack-papermono` | `m5stackPaperMono` | `m5stack-papermono` | 480×800 | — (drivers in the base target: `battery`, `backlight`, `tone`, `power`, `epaper`) |
| StopWatch | `@pocketjs/targets/m5stack-stopwatch` | `m5stackStopwatch` | `m5stack-stopwatch` | 466×466 | — |
| StickS3 | `@pocketjs/targets/m5stack-sticks3` | `m5stackStickS3` | `m5-sticks3` | 135×240 | `m5stackStickS3Peripherals` |
| CoreS3, SE, Lite | `@pocketjs/targets/m5stack-cores3` | `m5stackCoreS3` | `m5stack-cores3` | 320×240 | `m5stackCoreS3Bus` (CoreS3), `m5stackCoreS3SEBus` (SE, Lite) |
| AtomS3R | `@pocketjs/targets/m5stack-atoms3r` | `m5stackAtomS3R` | `m5stack-atoms3r` | 128×128 | `m5stackAtomS3RBus` |
| AtomS3 / AtomS3R | `@pocketjs/targets/m5stack-atoms3` | `m5stackAtomS3` | `m5stack-atoms3` | 128×128 | `m5stackAtomS3Peripherals` |
| Sugarat Round Badge | `@pocketjs/targets/sugarat-esp32s3-round` | `sugaratRound` | `sugarat-esp32s3-round` | 360×360 | `espIdfWifi` (`wifi`), `espIdfPeer` (`peer`); drivers in the base target: `battery`, `backlight`, `tone`, `power`, `imu`, `key` |
| MosaicoX | `@pocketjs/targets/sifli-sf32lb57-mosaicox` | `sifliSf32lb57MosaicoX` | `sifli-sf32lb57-mosaicox` | 480×480 | — |
| SF32LB57 e-paper | `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6` | `sifliSf32lb57EpdGyd7n6` | `sifli-sf32lb57-epd-gyd7n6` | 342×608, density 2 | — |
| D125CxR-DEMO-V1.0 | `@pocketjs/targets/aic-d125-demo132` | `aicD125Demo132` | `aic-d125-demo132` | 512×300, density 2 | — |
| Kindle Paperwhite 5 | `@pocketjs/targets/kindle-kpw5` | `kindleKpw5` | `kindle-kpw5` | 618×824, density 2 | `kindleKpw5Peripherals` |
| PocketBook | `@pocketjs/targets/pocketbook` | `pocketBook` | `pocketbook` | 480×272, density 2 | — (no `compose()`) |
| CardputerZero (HDMI) | `@pocketjs/targets/m5stack-cardputer-zero` | `m5stackCardputerZeroHdmi` | `m5stack-cardputer-zero-hdmi` | 360×640, density 2 | — (`compose()` takes a program, not modules) |
| nüvi 250 | `@pocketjs/targets/garmin-nuvi250` | `garminNuvi250` | `garmin-nuvi250` | 320×240 | — (no `compose()`) |
| TrimUI Brick | `@pocketjs/targets/trimui-brick` | `trimuiBrick` | `trimui-brick` | 512×384, density 2 | — (`compose()` takes a mode and hosts, not modules) |

Each M5Stack board also exports its BSP as a native module
(`m5stackTab5Bsp`, `m5stackStickS3Bsp`, …) and, on the boards whose
peripheral code needs the display or touch handles, a host module
(`m5stackTab5Host`, `m5stackStopwatchHost`, `m5stackCoreP4XHost`). Your own
modules list one of them in `depends`. The MosaicoX exports its board module
as `sifliSf32lb57MosaicoXBoard`, and the D125CxR-DEMO-V1.0 exports its BSP
module as `aicD125Demo132Bsp`.

| Optional module | What it puts on the device bridge |
| --- | --- |
| `m5stackTab5Peripherals` | INA226 bus voltage and current, RX8130CE RTC, BMI270 IMU, CPU temperature, USB-C / USB-A / headphone detect, panel IC, SD card listing, RS485 text, I2C scan; requests for switches, backlight, sleep and power-off |
| `m5stackStickS3Peripherals` | Front and side keys with ISR timestamps, PM1 battery level, charging and power-key clicks, BMI270 IMU, microphone level, speaker tones, brightness, NVS-backed values |
| `m5stackAtomS3Peripherals` | Button click / hold as `POCKET_BTN_CIRCLE` / `POCKET_BTN_CROSS`, MPU6886 or BMI270 IMU, IR NEC transmit, I2C scan, Wi-Fi scan, UART monitor, PWM, ADC, USB Serial/JTAG |
| `kindleKpw5Peripherals` | Battery level/charging/voltage/temp/cycles, EPDC panel temp/VCOM/waveform, E-Ink refresh count/latency/mode/dither/inversion, dual-tone cold/warm frontlight (`frontlight` / `warmth` requests), touch pressure & major radius, system wall clock |
| `sifliSf32lb57EpdGyd7n6Controls` | Not on the bridge, which SiFli does not have: `setFrontlight` (cool, warm or both), `refreshPanel`, `setVcom` and `milliseconds` from `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/controls` |
| `sifliSf32lb57EpdGyd7n6Speaker` | Not on the bridge either: `playTrack` starts a track of the application at a given time on the speaker, `stopTrack` ends it, from `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/speaker` |

</details>

Adding a board is a directory under `targets/` plus its exports in
`package.json` and `index.ts`; see [Contributing](#contributing).

## What you can do with it

- **Build and flash an app for a board with one command.** `pocket build`
  stages an ESP-IDF or SiFli SCons project, runs the vendor build and writes
  one `<output>.bin`; `pocket build --deploy` also flashes it.
- **Switch between JS and AOT per build.** `compose({ mode: "aot" })` compiles
  the same TypeScript sources with MicroTS into a Rust static library and
  generates the Cargo workspace for it; `mode: "js"` embeds a QuickJS bundle.
- **Add board peripherals and your own C code without touching the board.**
  Peripheral services and product plugins are `PocketNativeModule`s. A module
  declares ESP-IDF components or SCons sources, Kconfig lines, registry
  dependencies, lifecycle hooks (`init`, `beforeFrame`, `onRequest`, …) and
  the device-bridge fields it writes; `compose({ modules })` wires all of it
  into the firmware.
- **Pass hardware data to the app as typed fields.** C code calls
  `pocket_bridge_set_number("batteryLevel", 87)`; the app reads
  `device.batteryLevel`. In JS mode `connectDevice()` delivers the values each
  frame; in AOT mode the generated Rust host writes the same fields.
- **Keep an existing native project.** `pocket-targets-sync` writes autolink
  files (`autolink.cmake`, `autolink_scons.py`, merged `sdkconfig.defaults` /
  `proj.conf`, a C hook dispatcher) that an `idf.py`, `scons`, `cmake`,
  `west` or `cargo` project includes with one line.
- **Use a BSP without PocketJS.** Each `targets/*/bsp/*` directory is a plain
  ESP-IDF component with no PocketJS dependency, documented pin by pin with
  the upstream sources it was ported from.

## How it works

```mermaid
flowchart TB
  app["Your app<br/>main.tsx · pocket.host.config.ts"]
  plugin["Your native modules<br/>(optional)"]
  subgraph pkg["@pocketjs/targets"]
    target["targets/#lt;board#gt;<br/>BSP · host main.c · pocket.host.json<br/>partitions · sdkconfig / proj.conf"]
    core["core/<br/>module DAG · hook dispatcher · autolink generators"]
    kit["kits/esp-idf · kits/sifli · kits/aic<br/>project staging · AOT workspace · flashing"]
  end
  cli["pocket build / pocket build --deploy<br/>(@pocketjs/cli)"]
  sdk["Vendor SDK and flasher<br/>idf.py + esptool · scons + sftool · scons + upgcmd"]
  fw["#lt;output#gt;.bin on the board"]

  app --> cli
  plugin --> target
  target --> core --> kit
  cli --> kit --> sdk --> fw
```

| Layer | Directory | Responsibility |
| --- | --- | --- |
| Module model | [`core/`](./core/) | `defineNativeModule()`, topological resolution of `depends`, generation of `pocket_modules_gen.{h,c}` (the C hook dispatcher) and of autolink files for `esp-idf`, `sifli`, `cmake`, `zephyr` and `cargo` |
| SDK kits | [`kits/esp-idf/`](./kits/esp-idf/), [`kits/sifli/`](./kits/sifli/), [`kits/aic/`](./kits/aic/) | Turn a board spec into a `defineHostTarget()`-compatible object with `.compose()` and `.syncAutolink()`; stage the native project, generate the AOT Cargo workspace, run the SDK build, merge and flash binaries |
| ESP-IDF app host | [`kits/esp-idf/components/pocket_app`](./kits/esp-idf/components/pocket_app/) | ESP-IDF component that runs the app in JS or AOT mode on the board's display and inputs, plus the device bridge |
| Boards | [`targets/`](./targets/) | One directory per board: BSP, host `main.c`, host contract, defaults, optional peripheral modules, `index.ts` |

A board target is a PocketJS host target (`kind: "pocket-host-target/1"`) with
a `build` recipe, so `pocket check`, `pocket compile` and `pocket build` treat
it like a built-in host. **The host contract (`pocket.host.json`) states what
the device is** (viewport, cadences, input capabilities); **the build recipe
states how the firmware is made.** When composed modules add capabilities,
the adapter derives a new host contract that includes them.

## Quick start

### Prerequisites

| For | Install |
| --- | --- |
| Every build | [Bun](https://bun.sh) 1.2 or later, [`@pocketjs/cli`](https://www.npmjs.com/package/@pocketjs/cli) (`bun add -g @pocketjs/cli`), `@pocketjs/framework` 0.18 or later in the app, Rust through `rustup` |
| ESP32 boards | [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) `>=6.0,<6.3` (`IDF_PATH` set, or installed at `~/esp/esp-idf`), `esptool` (ships with ESP-IDF) |
| ESP32-S3 boards | Espressif's Xtensa Rust toolchain `esp`, installed with [`espup`](https://github.com/esp-rs/espup) |
| ESP32-P4 boards | The Rust toolchain pinned by PocketJS's `rust-toolchain.toml`, with the `riscv32imafc-unknown-none-elf` target |
| SiFli boards | [SiFli SDK](https://github.com/OpenSiFli/SiFli-SDK) (`SIFLI_SDK` set, or its `export.sh` sourced), `scons`, Rust target `thumbv8m.main-none-eabihf`, [`sftool`](https://github.com/OpenSiFli/sftool) |
| ArtInChip D125 boards | ArtInChip Luban-Lite 1.3.3 (`LUBAN_LITE_ROOT` set, or installed at `~/luban-lite`), `scons`, Rust target `riscv32imafc-unknown-none-elf`, `upgcmd` (ships in `$LUBAN_LITE_ROOT/tools/scripts/upgcmd`) |
| Kindle Paperwhite 5 | [Zig](https://ziglang.org/) (`zig` on `PATH`), Rust target `armv7-unknown-linux-gnueabihf`, root SSH access to the Kindle (`ssh kindle`) |
| PocketBook | [Zig](https://ziglang.org/), [`cargo-zigbuild`](https://github.com/rust-cross/cargo-zigbuild), `libclang`, Rust target `armv7-unknown-linux-gnueabi` |
| CardputerZero (HDMI) | [Zig](https://ziglang.org/), [`cargo-zigbuild`](https://github.com/rust-cross/cargo-zigbuild), Rust target `aarch64-unknown-linux-gnu`, root SSH access to the board |
| nüvi 250 | `clang`, `ld.lld`, `llvm-objcopy`, `rust-src` for PocketJS's Rust toolchain; a device with the [nuvi-kit](https://github.com/vuksavic/nuvi-kit) patch `apps` |
| TrimUI Brick | [Zig](https://ziglang.org/), [`cargo-zigbuild`](https://github.com/rust-cross/cargo-zigbuild), Rust target `aarch64-unknown-linux-gnu`, `adb`, a PocketJS newer than 0.18.0 |

Rust is needed in both modes: JS builds compile the PocketJS runtime archive
from source, AOT builds also compile the app library. The build adapters
source `$IDF_PATH/export.sh` or the SiFli SDK `export.sh` when `idf.py` or
`scons` is not on `PATH`. SiFli builds fetch the QuickJS-NG sources through
PocketJS unless `POCKETJS_QUICKJS_SOURCE` names a directory. They bake the
bundle's images into `<output>.epic`, a table of copies in formats EPIC reads,
and link it into the firmware. The bundle keeps its own copy of every image.

#### PocketJS sources

The native build compiles against the PocketJS source tree
(`platforms/<sdk>/`, `engine/`, the Cargo workspace); the npm package
`@pocketjs/framework` does not contain it. The first build for a framework
version downloads `pocketjs-<version>.tar.gz` from the PocketJS GitHub Release
`v<version>` (52.8 MB for 0.18.0), checks its size and SHA-256 against that
release's `pocket-release.json`, and unpacks it to
`~/.cache/pocketjs/sources/pocketjs-<version>`. Later builds read the cache.
A `@pocketjs/framework` installed as a PocketJS checkout (`bun link`, a
`file:` dependency) is used in place, without a download.

| Variable | Effect |
| --- | --- |
| `POCKETJS_ROOT` | Build against this PocketJS checkout; nothing is downloaded |
| `POCKETJS_CACHE_DIR` | Cache directory in place of `~/.cache/pocketjs` (`$XDG_CACHE_HOME/pocketjs` when `XDG_CACHE_HOME` is set) |
| `POCKETJS_RELEASE_BASE_URL` | Download from this URL in place of `https://github.com/pocket-nexus/pocketjs/releases/download`; the layout below it is `v<version>/pocket-release.json` |

### 1. Install

```sh
bun add @pocketjs/framework @pocketjs/targets
```

To track unreleased changes, install from Git instead:
`bun add github:pocket-nexus/pocket-targets`.

### 2. Point the app at a board

```ts
// pocket.host.config.ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackTab5 } from "@pocketjs/targets/m5stack-tab5";

export default defineHostConfig({
  host: m5stackTab5,
  app: {
    id: "com.example.tab5.hello",
    title: "Tab5 Hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "tab5-hello",
    framework: "solid",
    viewport: { fixed: { logical: [640, 360], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 60,
  },
});
```

[`examples/tab5-hello`](./examples/tab5-hello/) is a complete touch app for
the Tab5; [`examples/kindle-ink-studio`](./examples/kindle-ink-studio/) is an
E-Ink showcase studio for the Kindle Paperwhite 5.

### 3. Build and flash

```sh
pocket check                                         # validate app against the board's host contract
pocket build                                         # -> dist/runtime/tab5-hello.bin
pocket build --deploy -- --port /dev/cu.usbmodem101  # build, then flash over USB
```

`pocket build` writes to `dist/runtime/` beside the config unless `--out`
names another directory. The staged native project stays there for
inspection: `idf-project/`, `idf-build/` and, in AOT mode, `aot-workspace/`
(ESP-IDF); `sifli-project/` (SiFli); `aic-app/` (ArtInChip Luban-Lite); `kindle-project/` (Kindle Linux); `pocketbook-project/` (PocketBook); `linux-project/` (Linux KMS); `nuvi-project/` (nüvi). A changed `sdkconfig.defaults`,
(ESP-IDF); `sifli-project/` (SiFli); `aic-app/` (ArtInChip Luban-Lite); `kindle-project/` (Kindle Linux); `pocketbook-project/` (PocketBook); `linux-project/` (Linux KMS); `nextui-project/` (NextUI). A changed `sdkconfig.defaults`,
`proj.conf`, or `defconfig` triggers a clean reconfigure on the next build.

Arguments after `--` go to the flasher:

| ESP-IDF (`esptool`) | SiFli (`sftool`) | ArtInChip (`upgcmd`) | Kindle Linux (`ssh` / `scp`) |
| --- | --- | --- | --- |
| `--port <dev>` / `-p` (default `$ESPPORT`, or esptool auto-detect) | `--port <dev>` / `-p` (required; default `$SIFLI_PORT` or `$SFTOOL_PORT`) | `--port <dev>` / `-p` (optional UART0 for `aicupg`; default `$AIC_PORT`) | `--host <ssh-host>` / `-H` (default `$KINDLE_HOST` or `kindle`) |
| `--baud <rate>` / `-b` (default 460800) | `--baud <rate>` / `-b` (default 1000000) | `--baud <rate>` / `-b` (default 115200) | `--dir <remote-dir>` (default `/mnt/us/pocketjs/<output>`) |
| `--merged`: write the merged image at `0x0` (erases NVS) | `--with-bootloader`: also flash the bootloader | `--no-trigger`: skip UART0 `aicupg` trigger; `--no-reset`: skip reset | `--library` / `--no-library` (default on: install `/mnt/us/documents/<Title>.sh` + `--icon <png>`), `--kual` |
| `--esptool <cmd>` (or `$POCKET_ESPTOOL`) | `--sftool <cmd>` (or `$POCKET_SFTOOL`) | `--upgcmd <cmd>` (or `$POCKET_AIC_UPGCMD`) | `--no-run`, `--background` / `-d` |
| `--dry-run`: print the command only | `--dry-run`: print the command only | `--dry-run`: print the command only | `--dry-run`: print the commands only |

Without `--merged`, the ESP-IDF deploy writes each segment from
`flasher_args.json` at its own offset and leaves NVS data in place.

PocketBook deploys to a device mounted over USB: `--mount <dir>` / `-m` names
its storage root (default: the first mounted volume with an `applications`
directory), and `--dry-run` prints the copies only.

Linux KMS boards deploy over SSH: `--host <ssh-host>` / `-H` (default
`$POCKET_LINUX_HOST`), `--ssh-config <file>`, `--dir <remote-dir>` (default
`/opt/pocketjs/<output>`), `--enable` (also start at boot), `--no-run` and
`--dry-run`. The deploy installs a systemd unit and refuses to replace a
directory that `pocket build` did not install.

The nüvi deploys to its storage or SD card mounted over USB: `--mount <dir>` /
`-m` names the storage root (default: the only mounted volume with a `Garmin`
directory), and `--dry-run` prints the copy only.
NextUI devices deploy over `adb`: `--serial <id>` / `-s` names the device, and
`--dry-run` prints the commands only. The deploy replaces
`Tools/<platform>/<output>.pak` on the SD card, keeps its `args.txt`, and
refuses to replace a pak that `pocket build` did not install.

## Composing modules

### Board peripherals and AOT mode

```ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackStickS3, m5stackStickS3Peripherals } from "@pocketjs/targets/m5stack-sticks3";

export default defineHostConfig({
  host: m5stackStickS3.compose({
    mode: "aot",                          // "js" (default for StickS3) or "aot"
    modules: [m5stackStickS3Peripherals], // keys, battery, IMU, mic, speaker on the bridge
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

`compose()` returns a new target; the original is unchanged. Calls chain, and
`extend()` is an alias.

| ESP-IDF `compose()` option | Effect |
| --- | --- |
| `mode` | `"js"` or `"aot"`; a target rejects a mode it does not list (AtomS3: AOT only) |
| `modules` | Extra `PocketNativeModule`s, resolved with their `depends` |
| `sdkconfig` | `CONFIG_…` lines applied after board and module defaults |
| `partitions` | Partition table CSV that replaces the board's (a module's `espIdf.partitions` also replaces it) |
| `host` | Another `pocket.host.json` |
| `bridge` | App-level bridge fields and events for AOT code generation |
| `aot.images` | `"preload"`, `"in-place"` or `"none"`: how AOT images are loaded |
| `aot.textureBudget` | Texture budget in bytes for `"in-place"` images |
| `aot.customCrate` | Use a hand-written AOT crate instead of the generated workspace |
| `aot.customValueRust`, `aot.customEventRust` | Rust statements inserted into the generated value and event handlers |

| SiFli `compose()` option | Effect |
| --- | --- |
| `modules` | Extra `PocketNativeModule`s |
| `projConf` | `CONFIG_…` lines merged last into `proj.conf` |
| `host` | Another `pocket.host.json` |
| `linkerOrderFile` | Linker section ordering file (`-Wl,--section-ordering-file=`) |
| `nativeTextures` | `false` leaves out the table of images in EPIC's formats: less flash, and the CPU draws every image EPIC cannot read from the bundle. Default: `true`, and `false` on the e-paper board, which uses the software renderer and declares `display.grayscale` for grayscale texture baking |

| Kindle `compose()` option | Effect |
| --- | --- |
| `modules` | Extra `PocketNativeModule`s (e.g. `kindleKpw5Peripherals` or a custom C pixel module) |
| `cflags`, `ldflags`, `defines` | Extra compiler/linker flags and preprocessor defines |
| `host` | Another `pocket.host.json` |
| `sshHost` | Override default SSH host alias for `--deploy` |

| Linux KMS `compose()` option | Effect |
| --- | --- |
| `program` | `{ root }`: a Cargo package of your own in place of the kit's one-application program, built on `pocket-linux-panel` |
| `host` | Another `pocket.host.json` |
| `service` | Fields of the systemd unit: `user`, `groups`, `conflicts`, `after`, `minFreeKbytes`, `polkit`, `description` |

| NextUI `compose()` option | Effect |
| --- | --- |
| `mode` | `js` (default) or `aot` |
| `allowHosts` | Hosts the package's worker may fetch over HTTPS (JS mode). Default: none |

### Kindle E-Ink refresh

The Kindle runtime chooses the rectangle, waveform and time of every panel
update from the pixels that changed; the app draws and does not manage
refreshes. Changed 16×16 tiles that touch each other form a group:

| Content | Update |
| --- | --- |
| A group of black/white changes | `DU`, changed pixels only |
| A group that includes grays | `GL16`, changed pixels only |
| A group that keeps changing within 280 ms (drawing, scrolling, animation) | Black/white preview of the changed pixels: `A2` where the same pixels keep flipping, `DU` otherwise |
| Preview pixels, 0.5 s after the last change around them, or after 1 s next to content that keeps changing | `GL16`, restoring their grays |
| Tiles with ghosting: 0.5 s after motion, 3 s after other changes, at the latest 10 s after it appeared | `GLR16`, every pixel of those tiles |
| 30% or more of the screen in one frame | One `GLR16` update of the changed area, every pixel |
| Every sixth `GLR16` update of the same area | `GC16` instead, which flashes |

In dark mode `GLKW16` and `GCK16` replace `GLR16` and `GC16`. Updates are sent
and awaited on separate threads, so the app keeps running while the panel is
busy; content that changes again before the panel is done is sent once, with its
newest pixels.

| Request | Effect |
| --- | --- |
| `eink.refresh full` | Refresh the whole screen with `GC16` |
| `eink.refresh partial` | Refresh the whole screen with `GLR16`, without a flash |
| `eink.mode auto` | The rules above (default) |
| `eink.mode a2`, `eink.mode du` | Draw every change in black and white with that waveform; grays and ghosting stay as they are until the mode changes |
| `eink.mode glr16`, `eink.mode gc16` | Refresh every pixel of the changed tiles with that waveform |
| `eink.dither none`, `bayer`, `atkinson` | Gray conversion |
| `eink.invert 0`, `eink.invert 1` | Dark mode |
| `eink.swipe left`, `right`, `up`, `down` | Animate the next content or requested refresh |

### Your own native plugin

```ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "@pocketjs/targets/core";
import { m5stackStopwatch, m5stackStopwatchHost } from "@pocketjs/targets/m5stack-stopwatch";

const badge = defineNativeModule({
  id: "stopwatch-badge",
  root: import.meta.dir,
  depends: [m5stackStopwatchHost],           // gives access to m5_target/stopwatch.h
  espIdf: {
    components: ["./native/badge"],           // ESP-IDF component directory
    requires: ["badge"],
    idfDependencies: { "espressif/esp_jpeg": "1.3.2" },
    sdkconfig: ["CONFIG_ESP_WIFI_ENABLED=y"],
  },
  hooks: {
    headers: ["badge_plugin.h"],
    init: "badge_plugin_init",
    beforeFrame: "badge_plugin_before_frame",
    onRequest: "badge_plugin_on_request",
  },
  bridge: {
    fields: ["badgeSlots", "badgeActive"],
    events: [{ event: "badgeClosed", field: "badgeClosed", op: "increment" }],
  },
});

export default defineHostConfig({
  host: m5stackStopwatch.compose({ mode: "aot", modules: [badge] }),
  app: { /* … */ },
});
```

The generated `pocket_modules_gen.c` calls each hook in dependency order. The
board's `host/main.c` calls the dispatcher at fixed points of the firmware
lifecycle:

| Hook | C signature | Called |
| --- | --- | --- |
| `init` | `void fn(void)` | Once, after display and input bring-up, before the app starts |
| `onAppStart` | `void fn(pocket_app *app)` | Once, after `pocket_app_start` succeeds |
| `onGuestReady` | `void fn(void *context, struct JSContext *js_ctx)` | JS mode: after the QuickJS context exists, before the bundle runs |
| `beforeFrame` | `void fn(void *context)` | Every frame, before the app ticks |
| `beforePresent` | `int32_t fn(void *context, pocket_runtime *runtime)` | JS mode: every frame, after the runtime advances and before present; a non-zero status skips present and becomes the frame status |
| `afterFrame` | `void fn(void *context, int32_t status)` | Every frame, after present |
| `onRequest` | `void fn(void *context, const pocket_app_request *request)` | For each request string the app queued |
| `buttons` | `uint32_t fn(void *context)` | Every frame; the `POCKET_BTN_*` masks of all modules are OR-ed |

The headers in `hooks.headers` declare these functions and include what they
use (`pocket_app/app.h`, `pocket_app/bridge.h`, `pocket_runtime.h`). The
generated `pocket_modules_gen.h` is the same on every platform and only
forward-declares `struct pocket_app`, `struct pocket_app_request` and
`struct pocket_runtime`.

A module can also contribute host capabilities (`capabilities`), build-time
`.pak` asset bakers (`assets`) and mount points for other build systems
(`sifli`, `cmake`, `zephyr`, `cargo`). The full schema is in
[`core/module.ts`](./core/module.ts).

### The device bridge

The bridge carries values from native code to the app and request strings from
the app to native code.

```c
#include "pocket_app/bridge.h"

pocket_bridge_set_number("batteryLevel", 87);
pocket_bridge_set_bool("charging", true);
pocket_bridge_set_text("rs485Text", "OK");
pocket_bridge_post_event("powerKey", 1);   // queued, delivered once
```

- **JS mode**: call `connectDevice(host)` from `@pocketjs/targets/bridge`
  inside `mount()`. Every frame it delivers changed values to
  `hostNumber` / `hostText` / `hostArray`, events to `hostEvent`, and passes
  the strings from `takeRequests()` to the native request handler.
- **AOT mode**: `main.tsx` does not run. The adapter scans the MicroTS output
  for `device_<field>_mut()` accessors and generates the Rust code that writes
  each declared field and applies each event binding (`increment`, `add`,
  `set`, `push`). The accessors exist only when the app sets
  `model: "compiled"`; an app without it builds, and no bridge values,
  events or requests pass between it and the board.

Slot count, event FIFO depth and text / array limits are Kconfig options of
`pocket_app` (`CONFIG_POCKET_BRIDGE_*`).

### Driver interfaces

A driver interface is a typed contract for one device function (battery,
backlight, tone, key, …) on top of the device bridge. Application code imports
the interface and does not name the board; a native module or JS code
provides it. [drivers/README.md](./drivers/README.md) is the reference.

```ts
// board or product module: native provider
defineNativeModule({ id: "myboard-drivers", root: import.meta.dir,
  drivers: [provideDriver(std.battery), provideDriver(std.button, { name: "keyA" })], … });

// application (JS mode)
const battery = useDriver(std.battery);          // @pocketjs/targets/drivers/runtime
<Text>{battery.available() ? `${battery.level()}%` : "--"}</Text>
```

- Composition generates `pocket_drivers_gen.h` with typed publishers
  (`pocket_drv_battery_set_level(87)`) and the method prototypes the module
  defines (`void pocket_drv_backlight_setLevel(int32_t level, bool persist)`);
  the generated dispatcher turns `backlight.setLevel 80 1` requests into those
  calls. The module's C code reaches the app only through this header, which
  includes the platform's bridge header (ESP-IDF, Kindle Linux).
- Each provided interface adds `driver.<id>` to the target's capabilities;
  `app.features: ["driver.battery"]` makes `pocket check` refuse targets
  without a provider.
- `provideJsDriver(iface, factory)` implements an interface in the guest: as a
  fallback when the firmware has no native provider (desktop previews,
  simulators), or as an override (drivers on `io.i2c` / `io.uart` worker
  resources, composites of other drivers).
- `drivers/std.ts` defines `battery`, `backlight`, `tone`, `haptics`, `button`,
  `power`, `imu`, `wifi` and `peer`. Other interfaces use a namespaced id such as
  `sugarat.mic` (capability `driver.sugarat.mic`, default instance `mic`).

### Grove ports for drivers in TypeScript (ESP-IDF, JS mode)

A board's bus module installs `globalThis.pocketBus`
([drivers/bus.ts](./drivers/bus.ts)), on which the drivers of
`@pocketjs/targets/drivers/m5stack` run: I2C, plain wires, ADC, PWM and WS2812
lights on the board's Grove ports.

```ts
host: m5stackCoreS3.compose({ modules: [m5stackCoreS3Bus] }),
```

| Module | Ports (yellow, white) |
| --- | --- |
| `m5stackTab5Bus` | A (G53, G54) |
| `m5stackStopwatchBus` | A (G10, G11) |
| `m5stackStickS3Bus` | A (G9, G10), which M5Stack calls PORT.CUSTOM |
| `m5stackCoreS3Bus` | A (G2, G1), B (G9, G8), C (G17, G18) |
| `m5stackCoreS3SEBus` | A (G2, G1), also for the CoreS3 Lite |
| `m5stackAtomS3RBus` | A (G2, G1), which M5Stack calls PORT.CUSTOM |

- The module switches on the 5 V of the ports. A CoreS3 without a battery
  leaves it off while something else feeds 5 V into a port.
- One task works the wires, never the application's: `submit` copies the
  transaction into a queue and its completion comes with a later frame. 32
  transactions can wait.
- One I2C controller serves all ports, at 100 kHz, and moves to the port that
  asks. A wire operation takes the port from I2C, and I2C takes it back. Every
  step of a script ends with a STOP; a register read uses a repeated START.
- Two wires can have PWM at a time, from 5 Hz to 1 MHz.
- `espIdfBus({ ports: { A: [2, 1] }, i2cHz })` from
  `@pocketjs/targets/kits/esp-idf/bus` makes the module for another board.

### Wi-Fi and a link to one peer (ESP-IDF)

Two optional modules in `@pocketjs/targets/kits/esp-idf/net` connect an
ESP-IDF board to one program on the network:

```ts
// pocket.host.config.ts
host: sugaratRound.compose({
  modules: [
    espIdfWifi({ ssid: process.env.POCKET_WIFI_SSID, password: process.env.POCKET_WIFI_PASSWORD }),
    espIdfPeer({ url: "ws://192.168.1.20:8787/pad" }),
  ],
}),

// the application
const relay = usePeer();                          // @pocketjs/targets/drivers/peer
relay.onMessage((text) => …);
relay.send(JSON.stringify({ x, y }));
```

- **The firmware names the peer, not the application.** PocketJS gives the UI
  realm no network module: HTTP and MQTT are worker resources. `peer` is a
  device link like a serial line, and the build decides where it goes.
- `espIdfWifi` provides `wifi` on an ESP32-S3. At boot it joins the network
  that the application stored with `connect(persist = true)`, or the one named
  in the config, and tries again after 1 s doubling to 16 s. A stored password
  is plain text in NVS, and one from the config is plain text in the image.
  Modem sleep is off (`CONFIG_POCKET_WIFI_POWER_SAVE`).
- `espIdfPeer` provides `peer` over WebSocket, text messages only. It opens
  the link when a network interface has an address and opens it again 2 s after
  it was lost. One task writes to the socket, so `send` only queues (64
  messages); the socket has `TCP_NODELAY`. `wss:` checks the certificate
  against the ESP-IDF CA bundle.
- Received messages wait in the provider until the application acknowledges
  them: each frame the unacknowledged ones go to the app as one text value,
  and `usePeer` delivers each message once and acks it in the same frame. The
  module raises `CONFIG_POCKET_BRIDGE_TEXT_MAX` to 4096; a message can be up
  to 4080 bytes.

[examples/sugarat-gamepad](./examples/sugarat-gamepad/) uses two badges as
controllers for a browser game through a Bun relay.

## Keeping your own native project (bare mode)

When an existing `idf.py`, `scons`, `cmake`, `west` or `cargo` project owns
the build, generate the autolink files and include them:

```sh
bunx pocket-targets-sync --config pocket.host.config.ts --out .pocket-build/autolink
# several hosts in one config: --target <id>; without --out, files go to .pocket-build/autolink/<id>/
```

| Platform | Files | Include |
| --- | --- | --- |
| `esp-idf` | `autolink.cmake`, `sdkconfig.defaults` (board + modules + mode), `idf_component.yml`, `pocket_modules_gen.{h,c}` | `include(autolink.cmake)` in the project `CMakeLists.txt` before `components.cmake` and `project()`; `main` uses `POCKET_AUTOLINK_REQUIRES`, `POCKET_AUTOLINK_MODULES_C`, `POCKET_AUTOLINK_EMBED_FILES` |
| `sifli` | `autolink_scons.py`, `proj.conf`, `pocket_modules_gen.{h,c}` | `exec(open('autolink_scons.py').read(), globals())`, then `pocket_autolink(env, objs)` in the `SConscript` |
| `cmake` | `autolink.cmake`, `pocket_modules_gen.{h,c}` | `include(autolink.cmake)`, then `pocket_autolink_target(<target>)` |
| `zephyr` | `autolink.cmake`, `prj.conf`, `pocket_modules_gen.{h,c}` | `include(autolink.cmake)` before `find_package(Zephyr)` |
| `cargo` | `autolink_cargo.toml` | Merge `[dependencies]` and the `pocket-autolink` feature into the firmware crate |

For ESP-IDF, SiFli and ArtInChip targets, `pocket-targets-sync` locates the
[PocketJS sources](#pocketjs-sources) as `pocket build` does, downloading
them when needed, and writes the path into the autolink files:
`autolink.cmake` sets `POCKETJS_ROOT` unless `-DPOCKETJS_ROOT` or
`$POCKETJS_ROOT` is set, and `autolink_scons.py` sets
`os.environ["POCKETJS_ROOT"]` unless it is set.

An ESP-IDF project in bare mode also includes
`kits/esp-idf/components/pocket_app/components.cmake` after `autolink.cmake`
and before `project()`,
uses the board's `partitions.csv`, takes the board's `host/main.c` as its
`main.c` template and calls `pocket_app(TARGET … NAME … HOST_CONFIG …)`
from `main/CMakeLists.txt`. The project `pocket build` stages
(`dist/runtime/idf-project/`) is a working reference for all of these lines.

`core/` generates `cmake`, `zephyr` and `cargo` autolink files from module
mount points; **no board target in this repository uses those three platforms
yet.**

## Using a BSP without PocketJS

| Component | Board | Documentation |
| --- | --- | --- |
| `m5_bsp_tab5` | M5Stack Tab5 | [README](./targets/m5stack-tab5/bsp/m5_bsp_tab5/README.md) |
| `m5_bsp_corep4x` | M5Stack CoreP4X | [README](./targets/m5stack-corep4x/bsp/m5_bsp_corep4x/README.md) |
| `m5_bsp_stopwatch` | M5Stack StopWatch | [README](./targets/m5stack-stopwatch/bsp/m5_bsp_stopwatch/README.md) |
| `m5_bsp_papermono` | M5Stack PaperMono | [README](./targets/m5stack-papermono/bsp/m5_bsp_papermono/README.md) |
| `m5_bsp_sticks3` | M5Stack StickS3 | [README](./targets/m5stack-sticks3/bsp/m5_bsp_sticks3/README.md) |
| `m5_bsp_cores3` | M5Stack CoreS3 / CoreS3 SE / CoreS3 Lite | [README](./targets/m5stack-cores3/bsp/m5_bsp_cores3/README.md) |
| `m5_bsp_atoms3` | M5Stack AtomS3 / AtomS3R | [README](./targets/m5stack-atoms3/bsp/m5_bsp_atoms3/README.md) |
| `sugarat_round_bsp` | Sugarat Round Badge (SDGOODS ESP32-S3) | [README](./targets/sugarat-esp32s3-round/bsp/sugarat_round_bsp/README.md) |
| `kindle_kpw5_bsp` | Amazon Kindle Paperwhite 5 | [README](./targets/kindle-kpw5/bsp/README.md) |

Add the component directory to `EXTRA_COMPONENT_DIRS` and `REQUIRES` it. The
APIs return ESP-IDF handles (`esp_lcd_panel_handle_t`,
`esp_lcd_touch_handle_t`, `i2c_master_bus_handle_t`, …). For the SiFli
MosaicoX, `@pocketjs/targets/sifli-sf32lb57-mosaicox/board` exports the board
package, BSP and peripheral driver paths without importing PocketJS, for use
from a standalone SCons build.

## Repository layout

```text
core/                      module model, DAG resolution, C dispatcher, driver glue generator, autolink generators, PocketJS source lookup
drivers/                   driver interfaces: standard set (std.ts), guest runtime (runtime.ts, hub.ts), reference README
kits/
  esp-idf/                 ESP-IDF adapter, AOT workspace generator, esptool helpers
    components/pocket_app/ JS/AOT app host component and device bridge
    rust/                  pocket_app_aot (AOT host crate) and pocket_app_aot_build
    bridge.ts              connectDevice() for JS mode
  sifli/                   SiFli SCons adapter and sftool helpers
  aic/                     ArtInChip Luban-Lite SCons adapter and upgcmd helpers
  kindle/                  Kindle Linux E-Ink adapter, C runtime host, Zig CC + Cargo builder, SSH/Library deploy helpers
  pocketbook/              PocketBook adapter, Rust inkview host (host/), cargo-zigbuild builder, USB storage deploy
  linux/                   Linux KMS adapter, GL stub libraries, one-application Rust host (host/), KMS/touch crate (rust/), SSH and systemd deploy
  nuvi/                    nüvi adapter (AOT, Cargo + clang + ld.lld), USB storage deploy
targets/<board>/
  index.ts                 native modules + board target (createEspIdfBoardTarget / createSifliBoardTarget / createAicBoardTarget / createKindleBoardTarget / createPocketBookTarget / createNuviTarget)
  nextui/                  NextUI adapter, link stubs for SDL2, GLES 2 and ALSA, Tools pak, adb deploy
targets/<board>/
  index.ts                 native modules + board target (createEspIdfBoardTarget / createSifliBoardTarget / createAicBoardTarget / createKindleBoardTarget / createPocketBookTarget / createNextUiTarget)
  pocket.host.json         host contract: viewport, cadences, capabilities
  bsp/                     board support (plain ESP-IDF component, or SiFli board package)
  host/main.c              firmware entry: bring-up, pocket_app config, pocket_modules_* calls
  modules/                 optional peripheral modules
  partitions.csv, sdkconfig.defaults / proj.conf
tools/sync.ts              pocket-targets-sync CLI
examples/tab5-hello/       minimal touch app for the Tab5
examples/papermono-hello/  16 tones, motion, touch and front light for the PaperMono
examples/papermono-diff/   PaperMono 1 bpp differential updates on black and white backgrounds
examples/sugarat-drivers/  driver-interface app for the Sugarat round badge (battery, backlight, tone, key)
examples/sugarat-gamepad/  two Sugarat badges as controllers for a browser game (Wi-Fi, peer link, Bun relay)
examples/kindle-ink-studio/ E-Ink showcase studio for Kindle Paperwhite 5
examples/epaper-hello/     16 grays, fades, motion and touch for the SF32LB57 e-paper board
examples/epaper-mv/        71 s film on the same board: why e-paper is slow, and how its driver moves it
tests/                     bun test suites
```

## Development

`devDependencies` install `@pocketjs/framework` from npm with the type
definitions; the CI workflow runs the same commands.

```sh
git clone https://github.com/pocket-nexus/pocket-targets.git
cd pocket-targets
bun install          # @pocketjs/framework 0.18.0, @types/bun, typescript
bun test             # module DAG, codegen, staging, source download, flash-arg parsing
bun run typecheck    # tsc --noEmit
```

To test against unreleased PocketJS changes, replace
`node_modules/@pocketjs/framework` with a symlink to a PocketJS checkout that
has run `bun install`; builds then compile against that checkout.

The tests stage complete ESP-IDF and SiFli projects in a temporary directory
without running the SDKs, and run the source download against a local fake
release without network access. One test compiles the generated C dispatcher with
the host `cc` and is skipped when no C compiler is found. Firmware builds need
the SDKs from [Prerequisites](#prerequisites) and are checked on hardware.

Releases are cut by raising `version` in `package.json` on `main`:
[`release.yml`](./.github/workflows/release.yml) runs the tests, publishes
the package to npm through Trusted Publishing and creates the GitHub Release.

## Contributing

Board bring-ups, peripheral modules and SDK kits are welcome. A board is a
self-contained directory, so a contribution does not touch `core/` or other
boards.

**Adding an ESP-IDF board**

1. Create `targets/<vendor>-<board>/` with `bsp/<component>/` (a plain
   ESP-IDF component with no PocketJS includes), `host/main.c`,
   `pocket.host.json`, `partitions.csv`, `sdkconfig.defaults` and `index.ts`.
   An existing board of the same chip is the template.
2. In `index.ts`, declare the BSP with `defineNativeModule()` and the board
   with `createEspIdfBoardTarget()`; set `supportedModes` to the modes that
   fit the board's memory.
3. Export it from `package.json` (`exports`) and [`index.ts`](./index.ts), and
   add the target to the list in `tests/esp-idf-adapter.test.ts`.
4. Write the BSP `README.md`: board facts, API, upstream sources with commit
   hashes and licenses; keep upstream copyright and SPDX lines and put licence
   texts in `licenses/`.
5. Add the board to both READMEs, build and flash it with
   `examples/tab5-hello` or your own app, and put the commands and results in
   the pull request.

**Adding a SiFli board**: same steps with a SiFli board package under
`boards/<board>/`, `peripherals/SConscript`, `proj.conf` and
`createSifliBoardTarget()`; see
[`targets/sifli-sf32lb57-mosaicox`](./targets/sifli-sf32lb57-mosaicox/).

**Adding a peripheral module**: put the component under
`targets/<board>/modules/`, depend on the board's BSP or host module, and
declare hooks and bridge fields in the board's `index.ts`.

Run `bun test` and the type check before opening a pull request. Pull
request titles and commits use Conventional Commits (`feat(sticks3): …`,
`fix(esp-idf): …`, `docs: …`). Coding agents read [AGENTS.md](./AGENTS.md),
which lists the repository's invariants and checks.

## License

The code written for this repository is released under the [MIT License](./LICENSE).
Files ported from M5Stack, Espressif, Bosch Sensortec, LovyanGFX, SiFli and
other upstream projects keep their original copyright and SPDX headers and
licences (MIT, Apache-2.0, BSD-2-Clause, BSD-3-Clause). Each BSP `README.md`
lists its sources and licences; [`THIRD_PARTY_NOTICES.txt`](./THIRD_PARTY_NOTICES.txt)
is the index. Firmware that contains BSD-licensed code reproduces those
notices in its documentation.

PocketJS is a [Pocket Nexus](https://pocket.nexus) project.
