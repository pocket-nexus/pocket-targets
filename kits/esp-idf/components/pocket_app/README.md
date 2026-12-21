# pocket_app

The ESP-IDF component that runs a PocketJS application on a board. Every
ESP-IDF board target in `@pocketjs/targets` links it. The board's
`host/main.c` brings up power, buses, panel and touch, passes the handles to
`pocket_app_start`, and the component creates the display adapter, the
renderer and the input sources and runs the frame loop on its own task.

- **Two modes, one C API.** `CONFIG_POCKET_APP_MODE_JS` runs a `.pkb`
  bundle in the QuickJS guest; `CONFIG_POCKET_APP_MODE_AOT` links the app
  compiled by MicroTS into a Rust static library (`../../rust/pocket_app_aot`).
  The same display, renderer and input objects serve both modes.
- **Device bridge.** Named values and events from board code to the app's
  `device.ts`, request strings from the app to board code
  (`pocket_app/bridge.h`, `js/device-bridge.ts`).
- Targets: `esp32p4`, `esp32s3`. ESP-IDF `>=6.0,<6.3`. Needs a PocketJS
  checkout or the installed `@pocketjs/framework` for the `pocket_*`
  components it pulls in.

## How a project uses it

`pocket build` generates the whole project (`dist/runtime/idf-project/`), so
an app built through a board target never writes these lines. A project that
owns its build (bare mode) writes them itself.

**Project `CMakeLists.txt`**: include `autolink.cmake` and then
`components.cmake` after IDF's `project.cmake` and before `project()`:

```cmake
cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include("${CMAKE_CURRENT_LIST_DIR}/autolink.cmake")   # from pocket-targets-sync
include("<pocket-targets>/kits/esp-idf/components/pocket_app/components.cmake")
project(my_firmware)
```

`components.cmake` locates PocketJS (`-DPOCKETJS_ROOT`, `$POCKETJS_ROOT`, the
`POCKETJS_ROOT` that `pocket-targets-sync` writes into `autolink.cmake`, or a
checkout at `$POCKETJS_FRAMEWORK_ROOT`, `node_modules/@pocketjs/framework` or
a sibling `pocketjs/`), reads `CONFIG_POCKET_APP_MODE_*` from `sdkconfig` or
`sdkconfig.defaults` (IDF resolves component requirements before Kconfig is
loaded), and adds the PocketJS components that mode needs to
`EXTRA_COMPONENT_DIRS`: `pocket_runtime`, `pocket_display_esp_lcd`,
`pocket_input_gpio`, `pocket_input_touch`, on ESP32-P4 also
`pocket_display_esp_dpi` and `pocket_render_esp_ppa`, and in JS mode
`pocket_guest_quickjs`.

**`main/CMakeLists.txt`**: register the component, then embed the app:

```cmake
pocket_app(
    TARGET ${COMPONENT_LIB}
    NAME my_app                                # [a-z][a-z0-9_]*
    HOST_CONFIG "${CMAKE_SOURCE_DIR}/pocket.host.config.ts"
)
```

| Argument | Use |
| --- | --- |
| `TARGET`, `NAME` | Required. The component library that receives the app, and the C name of the app |
| `HOST_CONFIG [PROJECT_ROOT]` | Bare mode: the helper runs the Pocket CLI to compile the app (JS) or generate MicroTS sources (AOT) during the build |
| `BUNDLE` + `PROFILE_DIR` | JS mode with a precompiled `.pkb` and an exported host profile (what `pocket build` passes) |
| `AOT_DIR` + `PROFILE_DIR` | AOT mode with pregenerated MicroTS sources (what `pocket build` passes) |
| `AOT_CRATE` | AOT crate directory (default `<project>/aot`); `pocket build` passes its generated workspace |
| `DEPENDS` | Extra files that trigger recompilation |

The helper generates `pocket_app_embedded()`, which returns the embedded
image (bundle or AOT entry, host facts, profile hash, tick rate, viewport).
`pocket_strict_warnings(<target>)` turns on the warning set the board host code
compiles with (`-Wall -Wextra -Werror` and the checks IDF relaxes).

In AOT mode the helper builds the crate with `rustup run <toolchain> cargo`:
`xtensa-esp32s3-none-elf` with Espressif's `esp` toolchain on ESP32-S3,
`riscv32imafc-unknown-none-elf` with the toolchain pinned in PocketJS's
`rust-toolchain.toml` on ESP32-P4.

## C API

`pocket_app/app.h`:

| Call | Effect |
| --- | --- |
| `pocket_app_config_defaults(&config)` | Embedded image, heap and stack limits, task settings from Kconfig |
| `pocket_app_start(&config, &app)` | Create display, renderer and inputs, boot the app, start the app task; returns after the first presented frame |
| `pocket_app_stop(app)` | Stop the task and destroy runtime, renderer, display adapter and inputs; panel and touch handles stay the program's |
| `pocket_app_get_stats(app, &stats)` | Frames, errors, skipped and caught-up frames, frame times, minimum free stack |
| `pocket_app_run_internal(fn, ctx)` | Run `fn` on an internal-RAM stack (flash, NVS, FAT, Wi-Fi start) when the app task's stack is in PSRAM |
| `pocket_app_set_texture(app, name, rgb565, w, h, stride, &handle)` | Upload a picture (camera frame, decoded photo) and bind it to an image name, in both modes |
| `pocket_app_runtime(app)` | JS mode: the running `pocket_runtime` |
| `pocket_app_build_mode()` | The mode the firmware was built in |

`pocket_app_config` selects the display path
(`POCKET_APP_DISPLAY_ESP_LCD` for SPI/QSPI/I80 panels with GRAM,
`POCKET_APP_DISPLAY_ESP_DPI` for ESP32-P4 MIPI-DSI frame buffers,
`POCKET_APP_DISPLAY_CUSTOM`), the PPA renderer and its lane split on
ESP32-P4, input callbacks (`buttons`, `touch`, `axes`, `motion`, extra
`pocket_input_source_v1`s), heap and QuickJS limits, the task stack and its
memory caps, frame hooks (`before_frame`, `on_request`, `after_frame`,
`on_guest_ready`, `before_present`), catch-up frames and an optional
`wait_refresh` that paces frames to the panel's refresh. The board host
assigns the `pocket_modules_*` dispatcher functions to the hook fields.

`pocket_app/bridge.h`:

| Call | Effect |
| --- | --- |
| `pocket_bridge_set_number / _bool / _text / _array(name, …)` | Set a named value; the app receives it on the next frame when it changed |
| `pocket_bridge_post_event(name, value)` | Queue an event, delivered once |
| `pocket_bridge_set_request_handler(fn, ctx)` | Receive the request strings the app queues |
| `pocket_bridge_get_stats(&stats)` | Values and events refused because the slot table or FIFO was full; requests dropped because no handler was installed |

When touch is configured, the host publishes `pointerX`, `pointerY` and
`pointerDown` from it in both modes.

## Kconfig

| Option | Default | Meaning |
| --- | --- | --- |
| `POCKET_APP_MODE_JS` / `_AOT` | JS | Application mode; the project reads it before component discovery |
| `POCKET_APP_TASK_STACK` | 65536 | App task stack bytes; the QuickJS stack limit stays below it |
| `POCKET_APP_TASK_PRIORITY` | 5 | App task priority |
| `POCKET_APP_INTERNAL_STACK` | 8192 | Stack of the internal-RAM helper task used when the app task's stack is in PSRAM |
| `POCKET_BRIDGE_SLOTS` | 48 | Distinct bridge value names, including the pointer values |
| `POCKET_BRIDGE_EVENTS` | 16 | Event FIFO depth |
| `POCKET_BRIDGE_TEXT_MAX` | 96 | Longest text value in bytes |
| `POCKET_BRIDGE_ARRAY_MAX` | 256 | Longest array value in elements |
| `POCKET_APP_PROFILE` | n | Frame profiler: stage times, strip and allocation counts, logged with tag `pocket_prof` |
| `POCKET_APP_PROFILE_PERIOD_MS` | 1000 | Profiler report period |
| `POCKET_APP_PROFILE_SLOW_MS` | 100 | Log each frame at least this slow |

## Files

| File | Role |
| --- | --- |
| `components.cmake` | Included by the project `CMakeLists.txt`: PocketJS location, mode, component directories, CLI and Cargo defaults |
| `project_include.cmake` | `pocket_app()` and `pocket_strict_warnings()` |
| `aot_archive.cmake` | Copies and prepares the AOT library for the link |
| `include/pocket_app/app.h` | Application host API |
| `include/pocket_app/bridge.h` | Device bridge API |
| `include/pocket_app/aot.h` | C ABI of the AOT library (`create`, `tick`, `cadence_hz`, `destroy`) |
| `src/app.c` | Display, renderer and input creation; app task and frame loop |
| `src/app_js.c` | JS mode: runtime, QuickJS guest, `globalThis.pocketDevice` |
| `src/app_aot.c` | AOT mode: calls the library through `pocket_app/aot.h` |
| `src/bridge.c` | Value slots, event FIFO, request parsing |
| `src/input.c` | The program's input callbacks as one `pocket_input_source_v1` |
| `src/internal_call.c` | Helper task with an internal-RAM stack for an app task whose stack is in PSRAM |
| `src/profile.c`, `src/profile_tools.c` | Frame profiler (`CONFIG_POCKET_APP_PROFILE`): stage times, console, PC sampler |
| `js/device-bridge.ts` | JS-mode half of the bridge; `kits/esp-idf/bridge.ts` (exported as `@pocketjs/targets/bridge`) has the same code |

Board-specific code lives in each target's `host/` directory, not here.
