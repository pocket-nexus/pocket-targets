# Nintendo DSi

The DSi runs PocketJS's C runtime on the ARM9 (libnds), over the C SDK archive's software renderer. It's a DSi-only ROM: DS mode isn't supported. The DS's second load region holds the runtime's code, and the DSi's extra memory holds the application bundle.

| | |
|---|---|
| Processor | ARM9 (ARMv5TE, ARM946E-S), with the DSi's second load region |
| Screens | Two 256×192 screens, each with its own runtime display. Normal builds show the runtime's output on both; `PROFILE=1` gives the bottom screen to the timing overlay |
| Pixels | RGB565 surfaces from the runtime, converted to the screens' 15-bit pixels on flush |
| Input | Buttons (A/B/X/Y, shoulders, D-pad, Start, Select) and one touch contact. No analog axes |
| Audio | Not claimed |
| Host contract | [`pocket.host.json`](./pocket.host.json), `pocket-host/2`, `platform: "none"` |

## Build and run

The ROM is built in the devkitARM container (libnds, calico and ndstool come from there). The runtime's archive for `armv5te-none-eabi` is built with `build-std` on the Rust toolchain PocketJS pins, which needs the `rust-src` component.

```sh
docker pull devkitpro/devkitarm@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5
rustup component add rust-src --toolchain <the channel in PocketJS's rust-toolchain.toml>
```

1. **Generic runtime.** `pocket build --target nintendo-dsi --generic` makes `runtime/`, which holds `runtime.nds` with an empty bundle slot, `runtime.json` and `pocket.host.json`.
2. **Application.** `pocket pack --target nintendo-dsi --runtime <dir> --out app.nds` writes the application's bundle into the slot and its title and author into the DS banner. One ROM serves each application; nothing is relinked.
3. **Profile build.** `target.compose({ profile: true })` builds the ROM with `PROFILE=1`, which draws the frame timing on the bottom screen instead of the runtime's output. The overlay shows the FPS, then one bar per phase in milliseconds: wait, input, advance, present, and conversion (inside present). The last line is the damaged pixels per frame, in thousands.

The example in [`examples/nintendo-dsi-hello`](../../examples/nintendo-dsi-hello/) is a button reader. Its `runtime` and `pack` scripts are the two steps above.

## Native modules

Native code joins the ROM as composed modules, the same way the Kindle target composes its peripherals. A module declares its C sources and include directories under `dsi`, and a hook that the ROM's generated dispatcher calls:

```ts
import { defineNativeModule } from "@pocketjs/targets/core";
import { nintendoDsi } from "@pocketjs/targets/nintendo-dsi";

const natives = defineNativeModule({
  id: "my-app-natives",
  root: import.meta.dir,
  dsi: { sources: ["native/app.c"], includeDirs: ["native"] },
  hooks: { headers: ["app_hooks.h"], onGuestReady: "app_on_guest_ready" },
});

export const myDsi = nintendoDsi.compose({ modules: [natives] });
```

The hook has the signature `void fn(void *context, struct JSContext *js_ctx)`, and it runs once the QuickJS guest exists, before the application boots. The DSi loop also runs `init` (once, before boot), `beforeFrame` (before each tick) and `afterFrame` (after each present). `compose()` refuses the other hooks (`onAppStart`, `beforePresent`, `onRequest`, `buttons`), and modules that provide drivers or pak assets, because the DSi loop does not run them yet. The `headers` list names the header that declares the hook, so the dispatcher can call it. Module sources are compiled with the ROM's flags, plus `cflags` and `defines` from the module.

## Caveats

- **The TWL header.** Patching the ARM9 image in place leaves the TWL header's ARM9 SHA-1 digests (at `0x300` to `0x363`) as the ROM had them. melonDS runs the ROM regardless. Real DSi hardware may check those digests, and this has not been tested on one. Confirm against the DSi header specification before relying on the ROM there.
- **The banner.** The repack writes the title and author into version 1 banners only. A newer banner is refused rather than written with stale CRCs.
- **Touch.** The DS's touch panel is the bottom screen's. Each contact is reported with surface 1, the auxiliary screen, and the host reads one contact per frame.
- **Container engine.** Docker is the default. Set `POCKETJS_CONTAINER=podman` to use Podman, which takes the same arguments.

## Performance

Measured in melonDS (an emulator, so the figures are indicative, not hardware numbers), with the rescript-pocket app:

| Build | FPS | Present | Damage per frame |
|---|---|---|---|
| Static screen (no animation, no canvas) | 60.3 | 7 ms | 0 |
| Canvas, spinning square | 29.5 | 28 ms | 49k px |
| Canvas, bouncing square | 30.0 | 25 ms | 49k px |
| Canvas, spinning square removed | 30.0 | 24 ms | 49k px |

The display advertises partial refresh and a stable frame identity, so the runtime repaints only what changed. Before that, every frame repainted the whole screen.

**Known limitation.** A frame with a canvas or an animation still repaints the whole screen, so those frames run at about 30 FPS. The canvas is the confirmed cause. `Canvas.tsx` uploads a new texture each frame and frees the old one. Allocating and freeing textures changes the resource revision, which forces a full repaint. The fix is to write into one texture in place, which needs a guest op for the runtime's `update_texture_rect`. That op isn't exposed to the guest yet. The spinning square's full repaint is not explained yet.

## Code layout

```
kits/dsi/
  adapter.ts      the target's build: the generic runtime and its manifest
  native.ts       the SDK archive, QuickJS and the ROM's make, in the container
  repack.ts       the bundle slot and the application's repack
  banner.ts       the DS banner's title and author
  rom/Makefile    the ROM: the runtime, the host, QuickJS, and the application's natives
  runtime/        the ARM9 code: displays, input, present, guest, bundle, profile
targets/nintendo-dsi/
  index.ts        the target
  pocket.host.json  the host contract
  host/main.c     the host's main loop
tests/dsi-*.test.ts, tests/fixtures/dsi/
```

## Tests

- `tests/dsi-runtime.test.ts` compiles the portable runtime with `-Werror` on the host, and checks the present conversion against a reference, the CPU display's acquire and flush rules, the key and touch mapping, the package source's bounds and the empty slot. It checks the bundle slot at `-O0`, `-Os` and `-O3`, so the magic appears once in the image.
- `tests/dsi-repack.test.ts` checks the bundle slot's layout, the banner's title and CRC, and the repack's refusals.
- `tests/dsi-target.test.ts` checks the host contract, the build's source inputs, and that the example's features are the host's capabilities.

The device code (`input.c`, `profile.c`, `host/main.c`) only builds in the container, so it isn't covered by the host tests.

## Notes

- The bundle slot is 512 KiB. A larger application needs a different slot layout.
- The DS banner's icon is the default one. The repack writes only the title and author.
- The QuickJS revision is pinned in `kits/dsi/native.ts`. The first build clones it into PocketJS's source cache: `POCKETJS_CACHE_DIR` if set, else `$XDG_CACHE_HOME/pocketjs`, else `~/.cache/pocketjs`.
