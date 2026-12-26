# M5Stack CardputerZero, HDMI touch panel

A CardputerZero is a Raspberry Pi Compute Module 0 with a 320×170 screen, a
keyboard and an HDMI output, running Raspberry Pi OS (Debian 13). **This target
is the HDMI output with a 720×1280 touch panel**, held upright and drawn as
360×640 at density 2. The board's own screen and keyboard stay with the vendor
launcher.

| Fact | Value |
| --- | --- |
| SoC | RP3A0: 4 Cortex-A53 at 1 GHz, VideoCore IV (12 QPUs, 300 MHz) |
| Memory | Linux has 227 MiB of 512 MiB with the vendor image's firmware split |
| Display | KMS card `/dev/dri/card0`, connector `HDMI-A-1`, 720×1280 at 60 Hz |
| Touch | USB evdev device, type-B multitouch, 5 slots, 0..4096 on both axes |
| Userland | glibc 2.41, Mesa 26 (`vc4`), systemd; the program links against glibc 2.36 |

The board's USB port is a host for the touch panel, so deployment uses SSH over
Wi-Fi.

## Build and deploy

```sh
cd examples/cardputer-zero-hello
pocket build                                             # dist/runtime/application/
pocket build --deploy -- --host root@cardputerzero.local # install and start
pocket build --deploy -- --host root@cardputerzero.local --enable   # and at boot
```

The application is installed in `/opt/pocketjs/<output>` with the systemd unit
`<output>.service`. **The unit stops `lightdm` and `cardputerzero-hdmi-display`**,
the vendor service that starts the desktop when HDMI is plugged in: both hold the
KMS card. A second PocketJS unit does not stop the first; stop it by hand. While
the program runs, the unit lowers `vm.min_free_kbytes` from 16384 to 6144 and
restores the old value on stop. With the larger reserve the kernel swapped an
idle program out, and the first touch waited 1 to 1.5 s.

`POCKET_OPTIONS="…"` in `/etc/default/<output>` reaches the program:

| Option | Effect |
| --- | --- |
| `--touch-mount 0\|90\|180\|270[-mirror]` | How the glass lies on the picture |
| `--connector HDMI-A-1`, `--card /dev/dri/card0` | The KMS output |
| `--touch /dev/input/eventN` | The touch device; without it the first one is used |
| `--log-touch`, `--stats` | One line per contact, one line of frame times per second |

`systemctl kill -s USR1 <output>` writes the next frame to `/tmp/<output>.ppm`.

## A program of your own

`compose({ program, host, service })` keeps the board and replaces the program:
Pocket Shell's launcher runs this way. The crate depends on
[`pocket-linux-panel`](../../kits/linux/rust/pocket_linux_panel/), which owns the
KMS output (`Panel`), the overlay on the cursor plane and the touch panel
(`touch::Glass`, and one `touch::Touch` per runtime the program boots).

```ts
m5stackCardputerZeroHdmi.compose({
  host: resolve(import.meta.dir, "pocket.host.json"),
  program: { root: resolve(import.meta.dir, "program") },
  service: { description: "My kiosk", polkit: ["org.freedesktop.NetworkManager.network-control"] },
});
```

`service.polkit` names the polkit actions the program may take. A systemd service
has no login session, and polkit refuses it NetworkManager's joins by default. The
deploy installs `/etc/polkit-1/rules.d/50-<output>.rules`. **NetworkManager 1.52
does not tell polkit the caller's unit, so the rule covers each process of the
service's account that has no login session**, not the unit alone.
