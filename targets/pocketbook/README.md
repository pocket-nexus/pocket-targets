# PocketBook

PocketJS on **PocketBook e-readers**, rendered through the firmware's inkview
library with the [inkview-rs](https://github.com/simmsb/inkview-rs) bindings.

| Import | Export | Host ID | Logical viewport | Presentation | Modes |
| --- | --- | --- | --- | --- | --- |
| `@pocketjs/targets/pocketbook` | `pocketBook` | `pocketbook` | 480×272, density 2 | `integer-fit` | js only |

One host binary serves every model. It reads the panel size at startup and
centers the 960×544 render; on a panel narrower than 960 pixels it scales the
render down to fit.

Alberto (GitHub: `wonderbeel`) wrote the host and validated it on a PocketBook
Verse in
[pocket-nexus/pocketjs#172](https://github.com/pocket-nexus/pocketjs/pull/172).
It was part of the PocketJS repository (`programs/pocketbook/`) up to
PocketJS 0.18.0.

## Status

- **Device validation dates from 2026-07-24** and covers boot, render,
  scale-to-fit centering and animated partial updates on a PocketBook Verse
  (grayscale). It predates the host's move to the shared PocketJS Runtime;
  no device run is recorded for the current code. The
  [checklist](#device-testing-checklist) lists the open items.
- The refresh policy sends the bounding box of the changed tiles as one
  update. Only the first frame and a return from the background (`Show`) issue
  a full refresh; ghosting does not trigger one.

## Build

Prerequisites, besides those of
[every build](../../README.md#prerequisites):

```sh
rustup target add armv7-unknown-linux-gnueabi --toolchain <channel in PocketJS's rust-toolchain.toml>
cargo install cargo-zigbuild
# zig and libclang (rquickjs runs bindgen for this Rust target)
```

```ts
// pocket.host.config.ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { pocketBook } from "@pocketjs/targets/pocketbook";

export default defineHostConfig({
  host: pocketBook,
  app: {
    id: "com.example.pocketbook.hello",
    title: "PocketBook Hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "pocketbook-hello",
    framework: "solid",
    viewport: { fixed: { logical: [480, 272], presentation: "integer-fit" } },
    features: ["input.touch", "input.buttons", "text.glyphs.baked"],
    tickHz: 60,
  },
});
```

`pocket build` writes `dist/runtime/application/`:

```text
pocketbook-hello.app          launcher script the firmware lists
pocketbook-hello/
  pocketbook-host             host binary (armv7-unknown-linux-gnueabi, glibc 2.23)
  app.js, app.pak             application
```

The host crate is staged in `dist/runtime/pocketbook-project/` with a generated
`Cargo.toml` whose path dependencies name the PocketJS source tree.

- `libinkview.so` is loaded at run time, so the build needs no PocketBook SDK.
- LLVM lowers `f32::max` and `f32::min` to C23 functions (`fmaximum_numf`, …)
  that glibc 2.23 does not have. `build.rs` links `src/compat.c`, which
  defines them.
- `inkview` is pinned to Git revision
  `0e4ecab93f6e2907c255bb50bc4b6c1882779274`.

## Deploy

Connect the PocketBook over USB:

```sh
pocket build --deploy                                 # detect the mounted device
pocket build --deploy -- --mount /run/media/$USER/PB  # name its storage root
pocket build --deploy -- --dry-run                    # print the copies only
```

Detection takes the first volume under `/run/media/$USER`, `/media/$USER` or
`/Volumes` with an `applications` directory. The deployment copies the
launcher and the application directory into `applications/`. Eject the device
and open the application from its launcher; the firmware may need a rescan or
restart to list a new one.

## Host

The crate is in [`kits/pocketbook/host/`](../../kits/pocketbook/host/).

- `UiProgram` composes one PocketJS `Runtime` and one UI operation context.
  The Runtime computes DrawList damage, and its software renderer paints the
  damaged regions of a retained 960×544 RGBA8 target.
- `framebuffer.rs` compares 16×16 tiles inside the damage regions and copies
  changed pixels to inkview as RGB24. The firmware converts them to gray on
  grayscale panels.
- `refresh.rs` issues partial updates, dynamic updates while the panel is busy,
  and a cleanup partial update 200 ms after the last dynamic one. The policy is
  `InkRefresh` in `ink.rs`; it takes timestamps and the panel's busy state and
  makes no inkview call. A `Show` event invalidates the buffer and requests a
  full refresh.
- `input.rs` maps keys to PocketJS button masks and touches to logical
  coordinates.
- inkview's main thread forwards events to the program thread, which runs 30
  turns per second. An application at `tickHz: 60` advances two ticks per turn.

| Environment variable | Default | Meaning |
| --- | --- | --- |
| `POCKET_JS` | `app.js` | Path of the JS bundle |
| `POCKET_PAK` | `app.pak` | Path of the application pak |
| `RUST_LOG` | `info` | Log filter; the host logs panel size and geometry at startup |

The launcher redirects stdout and stderr to
`applications/<output>/pocketjs.log` on the device storage.

The unit tests run on the development machine, from a staged project:

```sh
cargo test --manifest-path dist/runtime/pocketbook-project/Cargo.toml
```

[`docs/INTEGRATION.md`](./docs/INTEGRATION.md) is the feasibility study and
[`docs/IMPLEMENTATION.md`](./docs/IMPLEMENTATION.md) the implementation
proposal of the original port, with its inkview API findings. Both describe
the PocketJS tree of July 2026; their guest and raster examples predate the
Runtime composition.

## Device testing checklist

Results are from the PocketBook Verse (grayscale, 758×1024) with the PocketJS
`hero` demo. A color device exercises the RGB path.

**Boot and render**

- [x] The app appears in the launcher and opens. *(Verse)*
- [x] The UI renders centered with letterbox borders. On the Verse the 960×544
      render is scaled to 758×429; the startup log line
      `pocketbook: panel WxH, … render WxH → disp WxH +(ox,oy)` shows the
      geometry. *(Verse)*
- [x] Text is crisp (font atlases are baked at 2×). *(Verse)*
- [x] Images render in grayscale. *(Verse)*
- [ ] Colored elements show color on a color panel (Era Color).

**Input**

- [ ] Tapping a button activates it.
- [ ] D-pad moves focus, OK activates, Back and Menu respond.
- [ ] Page-turn keys (Prev/Next) map to left/right.

**E-ink refresh**

- [x] Small changes update without a full flash; the spinner and progress bar
      animate through partial updates. *(Verse)*
- [x] The panel keeps up during animation and runs a partial update about
      200 ms after it settles. *(Verse)*
- [ ] No persistent ghosting after a few seconds idle.
- [ ] Returning from the background does one full redraw.

Reports of a crash, mis-render, touch offset or flicker help most with the
model name and `pocketjs.log`.
