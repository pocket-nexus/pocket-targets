# Driver interfaces

A **driver interface** is a typed contract for one device function: a
battery gauge, a backlight, a tone generator, a key. Application code imports
the interface and calls it; a **provider** implements it for a target. A
provider is native code composed into the firmware, or JS code registered in
the guest. The application does not change between targets that provide the
same interface, and it can test for providers at run time (`available()`) and
at build time (the `driver.<id>` capability).

```
 application            useDriver(std.battery).level()      backlight.setLevel(80, true)
 ───────────────────────────────────────────────────────────────────────────────────────
 interface              battery@1 { state level:i32 … }     backlight@1 { setLevel(level:i32, persist:bool) }
 ───────────────────────────────────────────────────────────────────────────────────────
 provider: native C     pocket_drv_battery_set_level(87)    void pocket_drv_backlight_setLevel(int32_t, bool)
           (generated   ──► bridge field battery_level      ◄── request "backlight.setLevel 80 1"
            glue)
 provider: JS           ctx.set("level", 87)                setLevel(level, persist) { … }
           (guest)
```

## Defining an interface

```ts
import { defineDriverInterface } from "@pocketjs/targets/drivers";

export const fan = defineDriverInterface({
  id: "fan",
  version: 1,
  state: { rpm: "i32", running: "bool" },
  events: { stalled: "void" },
  methods: { setDuty: ["percent:i32"], stop: [] },
});
```

| Part | Direction | Kinds | Bridge name |
| --- | --- | --- | --- |
| `state` | provider → app, latest value | `i32` `u32` `f32` `f64` `bool` `string` `f32[]` `i32[]` | field `<instance>_<member>` |
| `events` | provider → app, delivered once, FIFO | `void` `i32` `f64` `bool` | event `<instance>_<member>` |
| `methods` | app → provider, in call order | `"<arg>:<kind>"`, kinds `i32` `u32` `f32` `f64` `bool` `string` | request `<instance>.<method> <args>` |

- Instance names and member names match `/^[a-z][A-Za-z0-9]*$/`. An
  interface id is one or more such segments joined by dots (see
  [Namespaces](#namespaces)). A bridge name is at most **31 bytes**;
  `provideDriver` checks it.
- A `string` argument is the last argument; it receives the rest of the
  request text. A method has at most **8** numeric arguments.
- `on`, `instance`, `available`, `provider`, `interface` and `kind` are
  reserved member names.
- `version` is an integer. Adding a member keeps it; changing or removing a
  member raises it. A client serves only providers of its own version.
- Methods return nothing. Results come back as state or events.

`drivers/std.ts` defines `battery`, `backlight`, `tone`, `haptics`, `button`,
`power`, `imu`, `wifi` and `peer`, with units in their comments.

### Namespaces

The standard interfaces have single-segment ids. An interface defined by a
vendor, a board family or a product puts its namespace first:

```ts
export const mic = defineDriverInterface({ id: "sugarat.mic", version: 1, state: { db: "f32" } });
```

| Item | Value for `sugarat.mic` |
| --- | --- |
| Capability | `driver.sugarat.mic` |
| Default instance name | `mic` (the last segment) |
| Bridge names, C symbols | from the instance name: `mic_db`, `pocket_drv_mic_set_db` |

- Two interfaces with the same last segment (`sugarat.mic`, `acme.mic`) can
  be composed together when one of them gets an explicit instance name
  (`provideDriver(acmeMic, { name: "acmeMic" })`); otherwise composition
  throws `driver instance "mic" is provided by both …`.
- A client checks the interface id and version of the instance it attaches
  to, so `useDriver(acmeMic)` refuses an instance that serves `sugarat.mic`.
- Single-segment ids are reserved for interfaces in `drivers/std.ts`.

## Providing an interface in native code

A native module lists the instances it provides:

```ts
import { defineNativeModule, provideDriver } from "@pocketjs/targets/core";
import { std } from "@pocketjs/targets/drivers";

export const boardDrivers = defineNativeModule({
  id: "myboard-drivers",
  root: import.meta.dir,
  depends: [myBoardBsp],
  drivers: [
    provideDriver(std.battery),
    provideDriver(std.backlight),
    provideDriver(std.button, { name: "keyA" }),
    provideDriver(std.button, { name: "keyB" }),
  ],
  espIdf: { components: ["drivers/myboard_drivers"], requires: ["myboard_drivers"] },
  hooks: { headers: ["myboard_drivers.h"], init: "myboard_drivers_init", beforeFrame: "myboard_drivers_poll" },
});
```

Composition generates `pocket_drivers_gen.h`. For the instances above it
contains:

```c
#define POCKET_DRIVERS_REGISTRY "battery@1 backlight@1 keyA@1 keyB@1"
static inline void pocket_drv_battery_set_level(int32_t value);   /* field battery_level */
static inline void pocket_drv_battery_emit_low(int32_t value);    /* event battery_low */
static inline void pocket_drv_keyA_set_pressed(bool value);
static inline void pocket_drv_keyA_emit_click(void);
void pocket_drv_backlight_setLevel(int32_t level, bool persist);  /* the module defines it */
```

- The module's C code includes `pocket_drivers_gen.h` and nothing
  platform-specific to reach the application: the header includes the
  platform's bridge header (`pocket_app/bridge.h` on ESP-IDF,
  `pocket_kindle/bridge.h` on Kindle Linux). Hardware access stays in the
  BSP.
- The module **defines every method function** of every instance it
  provides; a missing one is a link error.
- The generated `pocket_modules_on_request` calls the driver dispatcher
  before the modules' own `onRequest` hooks. A request whose name is a driver
  method is converted to a typed call on the app task and is not passed on.
  A request with fewer numeric arguments than the method declares is dropped.
- `pocket_modules_init` publishes `POCKET_DRIVERS_REGISTRY` in the field
  `pocket_drivers` before the modules' `init` hooks run. The guest reads it to
  learn which instances, at which versions, the firmware serves.
- Publishers call `pocket_bridge_*`: thread-safe, not callable from an ISR.
- On ESP-IDF the header is a staged header-only component, `pocket_drivers`.
  A provider component lists it in `REQUIRES` (or `PRIV_REQUIRES`).
- Composition fails when two modules provide the same instance name, and on
  platforms without a device bridge (SiFli, ArtInChip).
- The target's host contract gains `driver.<interface id>` for each provided
  interface, so `app.features: ["driver.battery"]` makes `pocket check`
  reject targets without one.

## Using an interface in the application (JS mode)

```tsx
// main.tsx
import { mount } from "@pocketjs/framework/solid";
import { connectDrivers } from "@pocketjs/targets/drivers/runtime";
mount(() => {
  connectDrivers(); // connectDrivers(host) keeps an existing device.ts host for non-driver names
  return <App />;
});

// Status.tsx
import { useDriver } from "@pocketjs/targets/drivers/runtime";
import { std } from "@pocketjs/targets/drivers";
const battery = useDriver(std.battery);
const keyA = useDriver(std.button, { name: "keyA" });
keyA.on("click", () => useDriver(std.tone).play(880, 40));
export const Status = () => <Text>{battery.available() ? `${battery.level()}%` : "--"}</Text>;
```

- State members are Solid accessors; methods return `true` when a provider
  took the call.
- `connectDrivers` replaces `connectDevice`. Values and events whose names
  belong to no driver go to the optional legacy host, and the legacy host's
  requests are passed on after the driver requests, once per frame.
- Values of announced native instances that arrive before the application
  creates their client are kept and applied when it does.

## Providing an interface in JS

```ts
import { provideJsDriver } from "@pocketjs/targets/drivers/runtime";
import { std } from "@pocketjs/targets/drivers";

provideJsDriver(std.battery, (ctx) => {
  ctx.set("level", 100);
  ctx.set("external", true);
  return {};
});
```

| `priority` | Serves the instance when |
| --- | --- |
| `"fallback"` (default) | the firmware announces no native provider of the same version: desktop previews, simulators, boards without the hardware |
| `"override"` | always, also over a native provider: a driver written on top of `io.i2c` / `io.uart` worker resources, or a composite of other drivers |

## AOT mode

AOT builds do not run the guest runtime. The bridge schema contains every
driver field with its type, so the generated Rust host writes a field when
the app's `device.ts` declares it under its bridge name:

```ts
export let battery_level: i32 = 0;      // state battery.level
export let keyA_click: i32 = 0;         // void event: counts deliveries
export let battery_low: i32 = 0;        // valued event: holds the last payload
// methods: queue the request string
request(`backlight.setLevel ${level} ${persist ? 1 : 0}`);
```

Typed AOT stubs generated from the interfaces are not implemented.

## Streams of messages: the `peer` inbox

State keeps the latest value and an event carries a number, so a provider
that receives a stream of text (the `peer` interface) delivers it with
acknowledgement:

1. The provider numbers each message and keeps it.
2. Once a frame, when something changed, it publishes all unacknowledged
   messages that fit one text value as the state `inbox`:
   `<seq>|<length>:<text><length>:<text>…` (`seq` numbers the first message,
   `length` counts UTF-16 code units).
3. The application handles the messages it has not seen and calls
   `ack(seq)` with the last number; the provider drops those.

A publication that replaces one the application never read still holds every
unacknowledged message, so none is lost; one that arrives before the ack
repeats messages, which the reader skips by number. `drivers/inbox.ts` has the
reader, and `usePeer` (`@pocketjs/targets/drivers/peer`) runs it in a Solid
effect, so the ack request leaves in the frame the messages arrived. Messages
that arrive while no handler is registered are not acknowledged and wait.

**An interface takes no network address.** The UI realm has no network module
(PocketJS's `docs/WORKER.md`), and a driver method that opened a URL would be
one. `peer` therefore has no `open`: `espIdfPeer({ url })`
(`kits/esp-idf/net.ts`, `kits/esp-idf/components/pocket_peer/`) names the
peer where the firmware is composed.
