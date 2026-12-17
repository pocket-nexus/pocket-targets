# m5_pocket_aot

The Rust half of [`m5_pocket_app`](../../components/m5_pocket_app/) in AOT
mode (`no_std` + `alloc`). In AOT mode the PocketJS app is compiled by
MicroTS into Rust; a per-app crate wraps the generated code, implements
`DeviceApp` and calls `export_app!`. This crate turns that into the C ABI the
ESP-IDF host calls each frame.

## What it provides

- **The C ABI of `m5_pocket/aot.h`**, emitted by `export_app!`:
  `m5_pocket_aot_create`, `_tick`, `_skip`, `_cadence_hz`, `_destroy` and the
  texture calls behind `m5_pocket_app_set_texture`. `create` builds a
  `pocket_runtime::Runtime` from the exported host profile, registers an
  `AotGuest`, the software rasterizer (`pocket_raster::RasterRenderer`) and
  the C display, renderer and input sources `m5_pocket_app` created (adapted
  by `pocket_drivers::abi::{CDisplay, CRenderer, CInputSource}`), then runs
  `boot_aot_deferred` and `present`.
- **`Hosted<D>`**, the `AotApp` that each frame writes changed bridge values
  and events into the app model (then `invalidate`), translates the guest
  frame into `microts::Input` (`input::FrameInput`, touch presses included),
  runs the frame and passes queued request strings to the program.
- **`bridge`, `Field`, `device_fields!`**: typed access to
  `m5_pocket/bridge.h`; `device_fields!` maps bridge names to
  `device_<field>_mut()` accessors.
- **`M5Host`**: a `microts::Host` that admits every input channel.
- On the device (`target_os = "none"`): the global allocator over
  `pocket_host_alloc` / `realloc` / `free` and the panic handler over
  `pocket_host_panic` (`pocket_runtime/src/hooks.c` in PocketJS).
- On ESP32-P4: the `pocket_render_esp_ppa` C factory (`cabi` feature), which
  the C PPA renderer component calls.

[`../m5_pocket_aot_build`](../m5_pocket_aot_build/) is the per-app crate's
`build.rs` support: `emit()` places the exported host profile in
`OUT_DIR/pocket_profile.rs` and requires `POCKETJS_AOT_DIR`, which
`m5_pocket_app()` sets.

## The per-app crate is generated

Apps built through a board target do not write a crate.
[`kits/esp-idf/aot-gen.ts`](../../aot-gen.ts) generates
`<outdir>/aot-workspace/` on every AOT build:

| Generated file | Content |
| --- | --- |
| `Cargo.toml` | Standalone workspace, `staticlib` named `m5_pocket_app_aot`, `opt-level = "s"` with `opt-level = 3` for the engine crates, `panic = "abort"` |
| `build.rs` | `m5_pocket_aot_build::emit()` |
| `src/lib.rs` | `DeviceApp` for the generated `AppApp`: loads styles and fonts, loads images per `aot.images`, binds bridge fields and event bindings, exposes `device_requests_mut()` |
| `m5_pocket_aot/Cargo.toml`, `m5_pocket_aot_build/Cargo.toml` | Wrapper manifests that point at the sources in this directory and at the resolved PocketJS engine crates |

The generator reads the MicroTS output and binds only the bridge fields the
app's model has accessors for. Fields declared by composed modules come first,
in declaration order. `compose({ aot: { customValueRust, customEventRust } })`
inserts Rust statements into the generated handlers, and
`compose({ aot: { customCrate } })` replaces the generated crate with a
hand-written one that follows the same layout.

The `Cargo.toml` files committed next to these sources point at a
`third_party/pocketjs` checkout and are not used by `pocket build`; the
wrapper manifests above replace them.
