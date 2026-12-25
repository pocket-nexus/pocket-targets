# Sugarat drivers example

A 360×360 app for the [Sugarat round badge](../../targets/sugarat-esp32s3-round/) that reaches the hardware
only through driver interfaces (`../../drivers/`):

| Interface | Use in `app.tsx` |
| --- | --- |
| `std.battery` | level, voltage, USB power |
| `std.backlight` | the button cycles 20 / 60 / 100 % and stores the level (`persist`) |
| `std.tone` | 880 Hz / 40 ms on the button, 1760 Hz / 30 ms on a key click |
| `std.button` instance `key` | `click` events counted on screen |

`main.tsx` registers JS fallback providers for `battery` and `backlight`.
On the board the firmware announces native providers and they serve;
without the board (a desktop preview) the fallbacks do.

`app.features` lists `driver.battery`, `driver.backlight` and `driver.tone`,
so `pocket check` refuses a target that does not provide them.

```sh
pocket check
pocket build                                  # dist/runtime/sugarat-drivers.bin
pocket build --deploy -- --port <serial-dev>  # USB-Serial-JTAG
```

Flashing writes the factory partition at 0x10000 and replaces the SDGOODS
launcher; see the BSP README.
