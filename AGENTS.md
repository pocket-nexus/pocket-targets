# AGENTS.md

Instructions for coding agents that **use** `@pocketjs/targets` in an
application or firmware repository, or **change** this repository. Human
contributors follow the same rules; [README.md](./README.md) is the overview.

## What this repository is

`@pocketjs/targets` turns a PocketJS application into firmware for a specific
board. It ships board support packages (BSPs), the ESP-IDF app host
(`pocket_app`, JS or AOT mode), optional peripheral modules, and SDK
adapters that stage a native project, run `idf.py` / `scons` and flash with
`esptool` / `sftool` / `upgcmd`. Each board export is a PocketJS host target
(`kind: "pocket-host-target/1"`) with a `build` recipe, so the `pocket` CLI
builds it like a built-in host.

It is a Bun + TypeScript package with no build step: `package.json` exports
`.ts` files directly. `@pocketjs/framework` (>= 0.18) is an optional peer
dependency.

## Supported boards

| Import | Export | Host ID | Chip | Modes (default first) | Optional modules |
| --- | --- | --- | --- | --- | --- |
| `@pocketjs/targets/m5stack-tab5` | `m5stackTab5` | `m5stack-tab5` | ESP32-P4 | js, aot | `m5stackTab5Peripherals` |
| `@pocketjs/targets/m5stack-corep4x` | `m5stackCoreP4X` | `m5stack-corep4x` | ESP32-P4 | js, aot | — |
| `@pocketjs/targets/m5stack-papermono` | `m5stackPaperMono` | `m5stack-papermono` | ESP32-S3 | js, aot; needs a PocketJS newer than 0.18.0 | — (`m5stackPaperMonoDrivers` in the base target) |
| `@pocketjs/targets/m5stack-stopwatch` | `m5stackStopwatch` | `m5stack-stopwatch` | ESP32-S3 | js, aot | — |
| `@pocketjs/targets/m5stack-sticks3` | `m5stackStickS3` | **`m5-sticks3`** | ESP32-S3 | js, aot | `m5stackStickS3Peripherals` |
| `@pocketjs/targets/m5stack-atoms3` | `m5stackAtomS3` | `m5stack-atoms3` | ESP32-S3 | aot only | `m5stackAtomS3Peripherals` |
| `@pocketjs/targets/sugarat-esp32s3-round` | `sugaratRound` | `sugarat-esp32s3-round` | ESP32-S3 | js, aot | `espIdfWifi`, `espIdfPeer` (`sugaratRoundDrivers` in the base target) |
| `@pocketjs/targets/sifli-sf32lb57-mosaicox` | `sifliSf32lb57MosaicoX` | `sifli-sf32lb57-mosaicox` | SF32LB57 | js only (no `mode` option) | — |
| `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6` | `sifliSf32lb57EpdGyd7n6` | `sifli-sf32lb57-epd-gyd7n6` | SF32LB57 | js only (no `mode` option); needs a PocketJS newer than 0.18.0 | `sifliSf32lb57EpdGyd7n6Controls`, `sifliSf32lb57EpdGyd7n6Speaker` |
| `@pocketjs/targets/aic-d125-demo132` | `aicD125Demo132` | `aic-d125-demo132` | D125EDS | js only (no `mode` option) | — |
| `@pocketjs/targets/kindle-kpw5` | `kindleKpw5` | `kindle-kpw5` | MT8110 | js only (no `mode` option) | `kindleKpw5Peripherals` |
| `@pocketjs/targets/pocketbook` | `pocketBook` | `pocketbook` | PocketBook firmware (ARM Linux) | js only (no `compose()`) | — |
| `@pocketjs/targets/m5stack-cardputer-zero` | `m5stackCardputerZeroHdmi` | `m5stack-cardputer-zero-hdmi` | RP3A0 (Raspberry Pi CM0, Linux KMS) | js only (`compose({ program, host, service })`, no `modules`) | — |
| `@pocketjs/targets/nintendo-dsi` | `nintendoDsi` | `nintendo-dsi` | ARM9 (DSi, libnds) | js only (`compose()` adds native modules) | — |
| `@pocketjs/targets/garmin-nuvi250` | `garminNuvi250` | `garmin-nuvi250` | ARM926 (Garmin firmware) | aot only (no `compose()`) | — |
| `@pocketjs/targets/trimui-brick` | `trimuiBrick` | `trimui-brick` | Allwinner A133P (NextUI) | js, aot (`compose({ mode, allowHosts })`, no `modules`) | — |

The StickS3 host ID is `m5-sticks3`, not `m5stack-sticks3`; use it for
`--target` and `pocket-targets-sync --target`. Viewports and capabilities are
in each `targets/<board>/pocket.host.json`.

## Using @pocketjs/targets in another project

**Install PocketJS from the commit the targets are tested with**, until a
release after 0.18.0 contains it. README.md, "Install", lists what fails with
0.18.0. Use Bun; npm drops the native sources of a Git dependency.

```sh
bun add github:pocket-nexus/pocketjs#397d95774faf4f3f15d8ae65ea4e86e2984c6b91 @pocketjs/targets
```

AOT builds also need `pocketjs.wasm`, which the commit does not contain. After
each install, run `bun tools/wasm.ts` in `node_modules/@pocketjs/framework`
(Rust 1.98.1 with the target `wasm32-unknown-unknown`).

### Minimal setup

```ts
// pocket.host.config.ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackTab5 } from "@pocketjs/targets/m5stack-tab5";

export default defineHostConfig({
  host: m5stackTab5, // or m5stackTab5.compose({ mode: "aot", modules: [...] })
  app: {
    id: "com.example.app",
    title: "App",
    version: "0.1.0",
    entry: "main.tsx",
    output: "app",
    framework: "solid",
    viewport: { fixed: { logical: [640, 360], presentation: "native" } }, // match pocket.host.json
    features: ["input.touch", "text.glyphs.baked"],                    // subset of host capabilities
    tickHz: 60,                                                         // one of the host cadences
  },
});
```

```sh
pocket check                                   # schema, host contract and TypeScript validation
pocket build                                   # firmware -> dist/runtime/<output>.bin
pocket build --deploy -- --port <serial-dev>   # build and flash
pocket build --deploy -- --dry-run             # print the flash command without hardware
```

- **Match the app to the host contract.** `viewport.fixed.logical` is the
  host's `display.logicalViewports` entry, `features` are drawn from its
  `capabilities`, `tickHz` is one of its `cadences`. `pocket check` reports
  mismatches without building.
- **AOT apps** set `aot: true` in `app`, and the target is composed with
  `mode: "aot"`. An AOT app that reads device-bridge fields also sets
  `model: "compiled"`, so its `.ts` model compiles to the `AppModel` whose
  `device_<field>_mut()` accessors the generated host writes. Without it the
  app builds, and no bridge values, events or requests pass between it and
  the board. AtomS3 is
  AOT-only; `compose({ mode: "js" })` throws on it.
- **Flash arguments go after `--`.** ESP-IDF accepts `--port/-p`, `--baud/-b`,
  `--merged`, `--esptool`, `--dry-run`; SiFli accepts `--port/-p` (required),
  `--baud/-b`, `--with-bootloader`, `--sftool`, `--dry-run`; ArtInChip
  Luban-Lite accepts `--port/-p`, `--baud/-b`, `--upgcmd`, `--no-trigger`,
  `--no-reset`, `--dry-run`; Kindle Linux accepts `--host/-H`, `--dir`,
  `--no-run`, `--background/-d`, `--library`/`--no-library`, `--icon`,
  `--kual`, `--dry-run`; PocketBook accepts `--mount/-m`, `--dry-run`; Linux KMS
  accepts `--host/-H`, `--ssh-config`, `--dir`, `--enable`, `--no-run`, `--dry-run`; the nüvi
  accepts `--mount/-m`, `--dry-run`; NextUI accepts `--serial/-s`, `--dry-run`. Any
  other argument is an error. `--merged` writes the whole image at `0x0` and erases
  NVS; do not add it unless the user asks for a full erase-and-write.
- **Do not edit staged output** (`dist/runtime/idf-project/`,
  `aot-workspace/`, `sifli-project/`, `aic-app/`, `kindle-project/`,
  `pocketbook-project/`, `linux-project/`, `nuvi-project/`, `nextui-project/`,
  `autolink/`). Every build regenerates it.
  Change the config, the module definition or this package instead.
- **The first build of a framework version downloads the PocketJS sources.**
  The npm framework has no native sources, so `core/pocketjs-source.ts`
  fetches `pocketjs-<version>.tar.gz` (52.8 MB for 0.18.0) from GitHub
  Release `v<version>` of pocket-nexus/pocketjs, checks it against
  `pocket-release.json`, and caches it at
  `~/.cache/pocketjs/sources/pocketjs-<version>` (`POCKETJS_CACHE_DIR`
  replaces `~/.cache/pocketjs`). `POCKETJS_ROOT` builds against a checkout
  instead; `POCKETJS_RELEASE_BASE_URL` replaces the download URL. Do not
  edit the cache; a modified PocketJS belongs in a checkout named by
  `POCKETJS_ROOT`.

### Adding native code to an app

Declare a module with `defineNativeModule` from `@pocketjs/targets/core` and
pass it to `compose({ modules })`.

- `id` matches `/^[a-z0-9][a-z0-9_-]*$/` and is unique; the same `id` with
  another `root` throws `conflicting native module id`.
- `root: import.meta.dir`; relative paths in the spec resolve against it.
- `depends` lists the board module whose headers you include:
  `m5stackTab5Host` (`m5_target/tab5.h`), `m5stackStopwatchHost`,
  `m5stackCoreP4XHost`, `kindleKpw5Host` (`kindle_kpw5_host.h`), or a `…Bsp`
  module.
- Hook values are C function names (valid C identifiers). Signatures:

  | Hook | Signature |
  | --- | --- |
  | `init` | `void fn(void)` |
  | `onAppStart` | `void fn(pocket_app *app)` |
  | `onGuestReady` (JS mode) | `void fn(void *context, struct JSContext *js_ctx)` |
  | `beforeFrame` | `void fn(void *context)` |
  | `beforePresent` (JS mode) | `int32_t fn(void *context, pocket_runtime *runtime)`, non-zero skips present |
  | `afterFrame` | `void fn(void *context, int32_t status)` |
  | `onRequest` | `void fn(void *context, const pocket_app_request *request)` |
  | `buttons` | `uint32_t fn(void *context)` returning `POCKET_BTN_*` bits |

- The headers in `hooks.headers` declare the hook functions and include
  the headers for the types they use (`pocket_app/app.h`,
  `pocket_app/bridge.h`, `pocket_runtime.h`). The generated
  `pocket_modules_gen.h` only forward-declares `struct pocket_app`,
  `struct pocket_app_request` and `struct pocket_runtime`.
- Native code publishes data with `pocket_bridge_set_number/bool/text/array`
  and `pocket_bridge_post_event` (`pocket_app/bridge.h`). Declare the names
  in `bridge.fields` and `bridge.events` so AOT code generation binds them.
- **JS mode** delivers bridge data only when `main.tsx` calls
  `connectDevice(host)` from `@pocketjs/targets/bridge` inside `mount()`.
- **AOT mode** binds a field only when the MicroTS output has a matching
  `device_<field>_mut()` accessor; fields the app's `device.ts` does not
  declare are skipped. An app without `model: "compiled"` has no accessors,
  and the generated crate gives it an empty `NoModel` instead.

### Driver interfaces

Device functions an app uses on several boards go through driver interfaces
(`drivers/README.md`), not ad-hoc bridge names.

- Define interfaces with `defineDriverInterface` (`@pocketjs/targets/drivers`);
  use the ones in `drivers/std.ts` when they fit. Raise `version` when a
  member changes meaning or is removed.
- Ids outside `drivers/std.ts` carry a namespace: `<vendor or family>.<name>`
  (`sugarat.mic`). The capability is `driver.<id>`; the default instance
  name is the last segment.
- A native module lists `drivers: [provideDriver(iface, { name? })]`, its C
  code includes `pocket_drivers_gen.h` (on ESP-IDF its component lists
  `pocket_drivers` in `REQUIRES`) and defines every
  `pocket_drv_<instance>_<method>` function; a missing one is a link error.
- Bridge names are `<instance>_<member>` (fields, events) and
  `<instance>.<method>` (requests), at most 31 bytes. Do not publish those
  names by hand.
- JS mode: `connectDrivers(legacyHost?)` from
  `@pocketjs/targets/drivers/runtime` replaces `connectDevice`; clients come
  from `useDriver(iface)`, JS providers from `provideJsDriver`.
- AOT mode: declare `device.ts` fields under the bridge names; the driver
  fields are in the bridge schema with their types.
- Drivers need the device bridge: composing them for SiFli or ArtInChip
  throws.

### Keeping an existing native project (bare mode)

```sh
bunx pocket-targets-sync --config pocket.host.config.ts --out .pocket-build/autolink [--target <host-id>]
```

It writes the autolink files for the target's platform (`autolink.cmake`,
`sdkconfig.defaults`, `idf_component.yml` for ESP-IDF; `autolink_scons.py`,
`proj.conf` for SiFli; `pocket_modules_gen.{h,c}` for both). For ESP-IDF,
SiFli and ArtInChip it locates the PocketJS sources as `pocket build` does
and writes the path: `autolink.cmake` sets `POCKETJS_ROOT` unless
`-DPOCKETJS_ROOT` or `$POCKETJS_ROOT` is set, so an ESP-IDF project includes
`autolink.cmake` before `components.cmake`; `autolink_scons.py` sets
`os.environ["POCKETJS_ROOT"]` unless it is set. The README section
"Keeping your own native project" lists the include lines. The project
`pocket build` stages under `dist/runtime/idf-project/` is the reference for a
working ESP-IDF layout.

### Errors and their causes

| Message | Cause and fix |
| --- | --- |
| `unable to locate PocketJS sources (…)` | No `@pocketjs/framework` in the app's directory or its ancestors, and no `POCKETJS_ROOT`. Install the framework in the app, or set `POCKETJS_ROOT` to a PocketJS checkout. |
| `POCKETJS_ROOT=… has no …` | `POCKETJS_ROOT` names a directory without that platform's sources. Point it at a PocketJS checkout, or unset it to use the release download. |
| `unable to download …` / `… does not match …pocket-release.json` | The source download failed or arrived corrupted; nothing was cached. Retry, set `POCKETJS_RELEASE_BASE_URL` to a mirror, or set `POCKETJS_ROOT`. |
| `PocketJS <version> has no platforms/…` | The installed framework release predates that platform. Upgrade `@pocketjs/framework`. |
| `This PocketJS has no Gray8Class render target` | The SF32LB57 e-paper board and the PaperMono draw in a format newer than PocketJS 0.18.0. Install the commit above, or set `POCKETJS_ROOT` to a checkout whose `pocket_drivers.h` defines `POCKET_PIXEL_FORMAT_GRAY8_CLASS`. |
| `ENOENT … tools/quickjs-bytecode-compiler.c` | `@pocketjs/framework` 0.18.0 from npm lacks this file; JS mode of the StopWatch, PaperMono, Sugarat and D125 needs it. Install the commit above. |
| `AOT: the layout oracle … pocketjs.wasm is missing` | PocketJS is installed from a commit. Run `bun tools/wasm.ts` in the directory the message names. |
| `pocket_app: unable to locate PocketJS (platforms/esp-idf/pocket_runtime)` | A bare-mode ESP-IDF project without `POCKETJS_ROOT`. Run `pocket-targets-sync` and include its `autolink.cmake` before `components.cmake`, or pass `-DPOCKETJS_ROOT`. |
| `ESP-IDF not found; set IDF_PATH …` | No `idf.py` on `PATH` and no `export.sh` at `$IDF_PATH` or `~/esp/esp-idf`. |
| `SiFli SDK not found; set SIFLI_SDK …` | Set `SIFLI_SDK` or source the SDK's `export.sh`. |
| `target "…" does not support "js" mode` | The board lists other modes (AtomS3 is AOT-only). |
| `native module dependency cycle: a -> b -> a` | Two modules list each other in `depends`. |
| `conflicting bridge field type for "x"` | Two modules declare field `x` with different types. |
| `driver instance "x" is provided by both "a" and "b"` | Two composed modules provide the same instance name; give one `provideDriver(iface, { name })`. |
| `native drivers need the device bridge, which platform "…" does not have` | A module with `drivers` was composed for SiFli, ArtInChip or a generic platform. |
| `unknown esp-idf deploy option` / `unknown sifli deploy option` | An argument after `--` that the flasher helper does not accept. |
| `SiFli deploy requires --port` | SiFli has no port auto-detection; pass `--port` or set `SIFLI_PORT`. |
| `pocket_app: AOT mode supports esp32s3 and esp32p4` | AOT builds only on those chips. |

A changed `sdkconfig.defaults` (mode switch, new module, new `sdkconfig`
line) deletes `sdkconfig` and `idf-build/` and reconfigures; the slower next
build is expected.

## Changing this repository

### Layout: where a change belongs

| Change | Location |
| --- | --- |
| Module schema, DAG resolution, C dispatcher, autolink formats | `core/module.ts`, `core/codegen.ts`, `core/target.ts` |
| Driver interfaces, bindings, generated driver C glue | `core/driver.ts` |
| Standard driver interfaces, guest driver runtime | `drivers/std.ts`, `drivers/hub.ts`, `drivers/runtime.ts` |
| Locating or downloading the PocketJS sources | `core/pocketjs-source.ts` |
| ESP-IDF staging, `idf.py` invocation, AOT workspace, esptool | `kits/esp-idf/adapter.ts`, `aot-gen.ts`, `flash.ts` |
| ESP-IDF app host C code, Kconfig, `pocket_app()` CMake | `kits/esp-idf/components/pocket_app/` |
| AOT host crate (Rust) | `kits/esp-idf/rust/pocket_app_aot*/` |
| SiFli staging, SCons, sftool | `kits/sifli/adapter.ts`, `flash.ts` |
| SF32LB57 e-paper: streaming core, scan, waveforms, PMIC | `targets/sifli-sf32lb57-epd-gyd7n6/peripherals/epd_e0470a03/`; transition timing in `tests/sifli-epd-transition.c` |
| SF32LB57 e-paper: what a pixel shows while it changes, moving shapes, convergence and refresh policy | `targets/sifli-sf32lb57-epd-gyd7n6/host/epd_tone.c`, `epd_display.c`, `epd_page.c`; rules of the tones in `tests/sifli-epd-tone.c` |
| SF32LB57 e-paper: scrolled content, code that runs from PSRAM | `targets/sifli-sf32lb57-epd-gyd7n6/host/epd_page.c`, `psram_code.lds`; scenarios in `tests/sifli-epd-page.c` |
| SF32LB57 e-paper: image rows drawn by EPIC, its registers | `targets/sifli-sf32lb57-epd-gyd7n6/host/epd_blit.c`, `epd_blit_port.h` |
| PaperMono e-paper: what each scan drives, charge, grays, cleaning | `targets/m5stack-papermono/bsp/m5_bsp_papermono/src/epd_drive.c` |
| PaperMono e-paper: 1 bpp differential LUT and frame handoff | `targets/m5stack-papermono/bsp/m5_bsp_papermono/src/epd_diff.c`, `tests/papermono-diff.c` |
| PaperMono e-paper: SSD1677 registers and scans; the panel's task | `epd_panel.c`, `epd.c` beside it |
| PaperMono e-paper: tones and dot patterns | `targets/m5stack-papermono/host/m5_target_papermono/src/tone.c`; rules in `tests/papermono-tone.c` |
| ArtInChip Luban-Lite staging, SCons, upgcmd | `kits/aic/adapter.ts`, `flash.ts` |
| Kindle Linux E-Ink staging, C runtime, Zig CC + Cargo, SSH deploy | `kits/kindle/adapter.ts`, `flash.ts`, `runtime/` |
| Kindle refresh policy (what, when, which waveform) | `kits/kindle/runtime/src/eink_planner.{h,c}` |
| PocketBook staging, Rust inkview host, cargo-zigbuild, USB deploy | `kits/pocketbook/adapter.ts`, `flash.ts`, `host/` |
| Linux KMS staging, GL stub libraries, one-application program, SSH and systemd deploy | `kits/linux/adapter.ts`, `gl-stubs.ts`, `host/`, `flash.ts` |
| Linux KMS/GLES output, cursor-plane overlay, evdev touch panel (Rust crate) | `kits/linux/rust/pocket_linux_panel/` |
| nüvi staging, `device.ts` glue, USB storage deploy | `kits/nuvi/adapter.ts`, `flash.ts` |
| nüvi 250 program: firmware calls, touch, software rendering | `targets/garmin-nuvi250/host/` |
| NextUI staging, link stubs, Tools pak, adb deploy | `kits/nextui/adapter.ts`, `flash.ts` |
| TrimUI Brick program and pak launcher | `targets/trimui-brick/host/` |
| One board's drivers, pins, bring-up | `targets/<board>/bsp/`, `targets/<board>/host/` |
| One board's peripheral bridge | `targets/<board>/modules/` and its declaration in `targets/<board>/index.ts` |
| Public exports | `package.json` `exports` and root `index.ts` |
| Bare-mode CLI | `tools/sync.ts` |

### Invariants

1. **BSPs do not depend on PocketJS.** Nothing under `targets/*/bsp/`
   includes `pocket_*`, `pocket_app/*` or generated headers. PocketJS glue
   lives in `host/` and `modules/`.
2. **No runtime import of `@pocketjs/framework` in `core/`, the kit adapters
   or `targets/*/index.ts`.** Use `import type`. Board `index.ts` files import
   `createEspIdfBoardTarget` from `kits/esp-idf/adapter.ts`, never from
   `kits/esp-idf/index.ts`, which re-exports the JS-mode bridge
   (`bridge.ts`) and imports the framework at runtime.
   `targets/sifli-sf32lb57-mosaicox/board.ts` imports nothing beyond
   `node:path`.
3. **A target's enumerable keys are exactly the `PocketHostTarget` keys**
   (`build`, `host`, `kind`, `root`, `title`, plus `assets` when a module
   contributes bakers). `id`, `platform`, `modules`, `compose`, `extend` and
   `syncAutolink` are non-enumerable, because `defineHostConfig()` rejects
   unknown keys. The SiFli test asserts this.
4. **Generated output is deterministic and written with `writeFileIfChanged`**,
   so unchanged files keep their timestamps and Ninja / SCons / Cargo do not
   rebuild. Order follows the resolved DAG; lists are de-duplicated.
5. **Kconfig precedence, lowest to highest:** board `sdkconfig.defaults`;
   each module in dependency order (its `sdkconfigDefaults` files, then its
   `sdkconfig` lines); `compose({ sdkconfig })`; the mode line
   (`CONFIG_POCKET_APP_MODE_*`). The last definition of a symbol wins.
   SiFli `proj.conf` follows the same rule: board `projConf`, module
   `projConf` in dependency order, `compose({ projConf })`.
6. **`host/main.c` calls every dispatcher entry point**:
   `pocket_modules_init()` before `pocket_app_start`,
   `before_frame` / `after_frame` / `on_request` in the app config,
   `buttons`, `on_guest_ready` and `before_present` when the matching
   `pocket_modules_has_*()` returns true, and
   `pocket_modules_on_app_start(app)` after start. Copy this block from an
   existing board.
7. **Host IDs are public API.** The `id` in `pocket.host.json` and the target
   spec are used in `--target`. Do not rename them.
8. **ESP-IDF range `>=6.0,<6.3`** appears in every `idf_component.yml` and as
   the autolink default; change all of them together.
9. **Third-party code keeps its origin.** Keep upstream copyright and
   `SPDX-License-Identifier` lines. Record the repository, tag or commit, and
   files in the BSP `README.md`; put licence texts in `licenses/`; add the
   source to `THIRD_PARTY_NOTICES.txt`.
10. **Warning rule: C code compiles warning-free under `-Wall -Wextra -Werror`.**
    Every ESP-IDF component's `CMakeLists.txt` calls
    `pocket_strict_warnings(${COMPONENT_LIB})` (from `pocket_app`'s
    `project_include.cmake`) and falls back to
    `-Wall -Wextra -Werror` when the command is absent, so a BSP builds in a
    project without PocketJS. New components follow the same pattern.
11. **Build outputs stay out of Git**: `.pocket-build/`, `dist/`, `build/`,
    `target/`, `managed_components/`, `sdkconfig`, `*.bin`, `*.pkb` (see
    `.gitignore`). Validation logs, screenshots and receipts do not get
    committed either; put commands and results in the pull request.

### Adding a board

1. Copy the closest existing board of the same chip to
   `targets/<vendor>-<board>/` and replace the BSP, `host/main.c`,
   `pocket.host.json` (`format: "pocket-host/2"`), `partitions.csv` and
   `sdkconfig.defaults` (or, for SiFli, `boards/<board>/`,
   `peripherals/SConscript` and `proj.conf`).
2. In `index.ts`: `defineNativeModule` for the BSP (and a host module if
   peripheral modules need handles), then `createEspIdfBoardTarget` /
   `createSifliBoardTarget`. Set `supportedModes`, `defaultMode`,
   `defaultAotImages` and `defaultAotTextureBudget` from the board's memory.
3. Add `./<board>` to `package.json` `exports`, re-export from root
   `index.ts`, and add the target to `allTargets` in
   `tests/esp-idf-adapter.test.ts` (or a SiFli test).
4. Write `bsp/<component>/README.md` in the format of the existing BSPs:
   overview, API table, board facts, sources with revisions, licences.
5. Add a row to the board tables in **both** `README.md` and
   `README.zh-CN.md`, and to the table in this file.

### Checks

```sh
bun install
bun test
bun run typecheck
```

- Both must pass before you report a change as done. The dispatcher compile
  test needs a host C compiler and is skipped without one; say so if it was
  skipped.
- `bun test` does not compile BSP or host C code. When ESP-IDF or the SiFli
  SDK is installed, build an app for the affected board (`pocket build` in
  `examples/tab5-hello` for Tab5, or a config for the board). When it is not,
  state that the C change was not compiled.
- **Do not claim hardware validation you did not perform.** Flashing needs the
  board on a serial port; report the port, mode and observed behaviour, or
  state that the change is untested on hardware.

### Documentation

- `README.md` and `README.zh-CN.md` carry the same content; change both in
  the same commit.
- Prose states the mechanism and concrete facts (pins, sizes, timings,
  commands). No slogans, no filler adverbs ("simply", "just", "seamlessly").
- BSP READMEs are hardware references: every pin, address and timing they
  state comes from the source code or the cited upstream revision.

### Commits and pull requests

- Conventional Commits with a scope: `feat(sticks3): …`, `fix(esp-idf): …`,
  `feat(core): …`, `fix(targets): …`, `docs: …`, `ci: …`.
- One board or one kit per pull request where possible. Put reproducible
  commands, the board, the mode and the results in the description.
- **A version change publishes.** When a push to `main` raises `version` in
  `package.json`, `.github/workflows/release.yml` tests, publishes
  `@pocketjs/targets` to npm and creates the `v<version>` GitHub Release. Do
  not change `version` unless the user asks for a release. Files outside the
  `files` list in `package.json` are not in the npm package; a new top-level
  directory that consumers need goes into that list.
