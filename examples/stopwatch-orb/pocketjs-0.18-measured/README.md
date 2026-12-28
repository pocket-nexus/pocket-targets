# Reproduce the StopWatch builds

Both examples used the same patched PocketJS sources. Start in the root of
pocket-targets with Bun, ESP-IDF for ESP32-S3 and the Espressif Rust toolchain
installed. Source the ESP-IDF export script and the espup export script for
your machine. Make sure the esp toolchain's bin directory is on PATH.

Use a fresh sibling checkout for the measured engine.

```sh
targets="$PWD"
patches="$targets/examples/stopwatch-orb/pocketjs-0.18-measured"
git clone --branch v0.18.0 --depth 1 https://github.com/pocket-nexus/pocketjs.git ../pocketjs-measured
export POCKETJS_ROOT="$(cd ../pocketjs-measured && pwd)"
git -C "$POCKETJS_ROOT" rev-parse HEAD
# cd651c36f9d12e037eaa50a910be97d1997f58a8
git -C "$POCKETJS_ROOT" apply --index "$patches"/0001*.patch "$patches"/0002*.patch
git -C "$POCKETJS_ROOT" write-tree
# cd2f33e9d0cd3491b783d0d2f6844e4a7d52c0d1
(cd "$POCKETJS_ROOT" && bun install --frozen-lockfile)
bun install --frozen-lockfile
export CARGO_BUILD_JOBS=3 CMAKE_BUILD_PARALLEL_LEVEL=3
for example in stopwatch-orb stopwatch-orbs; do
  (
    set -e
    cd "$targets/examples/$example"
    bun "$POCKETJS_ROOT/tools/pocket.ts" check
    bun "$POCKETJS_ROOT/tools/pocket.ts" build --out "$PWD/dist/out-app"
    bun "$POCKETJS_ROOT/tools/pocket.ts" build --config bench.host.config.ts --out "$PWD/dist/out-bench"
  ) || break
done
```

0001 works around a missed redraw with chunked comparisons on Xtensa
(esp rustc 1.97, LLVM 21.1.3). The original local snapshot after this fix
was 7a8eafd9baaddf75771d4ac73562c091720ccd52. 0002 adds the measured Points
implementation. The tree hash verifies both patches including new files.

## Using the development branch instead

PocketJS codex/points-handoff at 0394fa9b7ead480da2c99df03c44795d02b7b0f6
is based on fd65cc6b37fa82e8f58da7b532ce3d8d74bc32b1. It includes newer
culling and coordinate handling and has no board measurements here.
For that checkout, set POCKETJS_ROOT to its absolute path and apply only
the Xtensa workaround before installing dependencies and building as above.
The surrounding function changed, so reduce the required patch context.

```sh
git -C "$POCKETJS_ROOT" apply -C1 "$patches/0001-xtensa-common-prefix.patch"
```
