# TrimUI Brick

A handheld with buttons that runs [NextUI](https://github.com/LoveRetro/NextUI).
The application is a Tools pak: NextUI starts it full-screen, and Menu quits.

| Fact | Value |
| --- | --- |
| SoC | Allwinner A133P, PowerVR GE8300 |
| Display | 1024×768 on fbdev (`/dev/fb0`), drawn as 512×384 at density 2 |
| Graphics | TrimUI's SDL 2.30.8 in `/usr/trimui/lib`, GLES 2 |
| Input | evdev device `TRIMUI Player1` |
| Sound | ALSA `default` |
| Userland | kernel 4.9.191, glibc 2.33 |

**The Brick has no KMS output.** `/dev/dri/card0` belongs to the PowerVR driver
and there is no `libgbm`, so [`kits/linux`](../../kits/linux/) does not run on
it. TrimUI's SDL2 has a `mali` video backend that sets up PowerVR's EGL on
`/dev/fb0`.

## Build and deploy

The program needs `Evdev::set_axis_buttons` and `Pcm::open_latency`, which
PocketJS 0.18.0 does not have (pocket-nexus/pocketjs#778). Until a release
contains them, an application installs the PocketJS commit named in
[Install](../../README.md#1-install); in this repository `bun install` does.

```sh
cd examples/trimui-brick-hello
pocket build                          # dist/runtime/application/trimui-brick-hello.pak
pocket build --deploy                 # and copy it to Tools/tg5040 on the SD card
```

NextUI exposes a root `adb` shell over USB. The link needs no files from the
device: the kit generates stub libraries with the functions that the sources
declare, and the Brick's own libraries take their place at run time.

`compose({ mode: "aot" })` links a MicroTS application: no package, no QuickJS,
and neither `audio.pcm` nor a worker. `compose({ allowHosts: ["api.example"] })`
names the hosts a package's worker may fetch.
[`examples/trimui-brick-fetch`](../../examples/trimui-brick-fetch/) does that.

## Files in the pak

| File | Content |
| --- | --- |
| `launch.sh` | Finds the gamepad by name in `/proc/bus/input/devices` and starts the program |
| `pocket-trimui-brick`, `app.pkb` | The program and the application |
| `hosts.txt` | `allowHosts`, one per line |
| `args.txt` | Yours, kept by a deploy: `--cpu` renders with the CPU into fbdev, `--vsync` sets swap interval 1 |
| `log.txt` | Output of the last run |

## Buttons

| Button | Code | Bit |
| --- | --- | --- |
| A (right), B (bottom) | 305, 304 | `CIRCLE` (the framework's confirm), `CROSS` |
| X (top), Y (left) | 308, 307 | `TRIANGLE`, `SQUARE` |
| L1, R1 | 310, 311 | `LTRIGGER`, `RTRIGGER` |
| L2, R2 | `ABS_Z`, `ABS_RZ` (-32768 at rest, 32767 pressed) | `ZL`, `ZR` past the middle |
| Select, Start | 317, 318 | `SELECT`, `START` |
| D-pad | hat | `UP`, `DOWN`, `LEFT`, `RIGHT` |
| Menu | 316 | Quits on release, unless Vol- or Vol+ (114, 115) went down meanwhile: NextUI uses Menu+Vol for the brightness |

The power button and automatic sleep are not handled. Quit with Menu first.

## Sound and network

`host/src/audio.rs` mixes up to four streams to 44.1 kHz stereo. A `SCHED_RR`
thread writes blocks of 512 frames and keeps about 100 ms queued, so sound starts
up to that much later. TrimUI's SDL refills only after a whole dmix period of
21.3 ms, which underran under GPU load.

`host/src/net.rs` serves `net.http` with rustls and Mozilla's roots compiled in:
**the Brick has no CA bundle.** Requests go over HTTPS to the allowed hosts only,
and redirects are not followed.
