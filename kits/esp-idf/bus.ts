// The Grove ports of an ESP-IDF board for drivers in TypeScript: the native
// side of `globalThis.pocketBus` (drivers/bus.ts). No @pocketjs/framework
// import: host configs and board files may import it.
import { defineNativeModule, type PocketNativeModule } from "../../core/index.ts";

export interface EspIdfBusOptions {
  /** GPIO of the yellow and the white wire of each port, by the port's name: `{ A: [2, 1] }`. I2C: yellow is SDA and white is SCL. */
  readonly ports: Readonly<Record<string, readonly [yellow: number, white: number]>>;
  /** 100000 (default) to 400000: the slowest chip on the ports sets the limit. */
  readonly i2cHz?: number;
  /** Modules whose `init` comes first, such as one that switches on the 5 V of the ports. */
  readonly depends?: readonly PocketNativeModule[];
}

/**
 * Installs `globalThis.pocketBus`, on which the drivers of
 * `@pocketjs/targets/drivers/m5stack` and those of `defineUnit()` run: I2C,
 * plain wires, ADC, PWM (two at a time) and WS2812 lights. A task of its own
 * works the wires, never the application's. JS mode only: a MicroTS AOT
 * program has no `globalThis`.
 *
 * The board targets export the module for their own ports, for example
 * `m5stackStickS3Bus`.
 */
export function espIdfBus(options: EspIdfBusOptions): PocketNativeModule {
  const ports = Object.entries(options.ports), { i2cHz = 100_000 } = options;
  if (!ports.length || ports.length > 8) throw new Error("espIdfBus: 1 to 8 ports");
  const pins = new Set<number>();
  for (const [name, wires] of ports) {
    if (!/^[A-Za-z0-9_]{1,7}$/.test(name)) throw new Error(`espIdfBus: a port's name is 1 to 7 letters or digits, not ${JSON.stringify(name)}`);
    if (wires.length !== 2) throw new Error(`espIdfBus: port ${name} has two wires`);
    for (const pin of wires) {
      if (!Number.isInteger(pin) || pin < 0 || pin > 54) throw new Error(`espIdfBus: port ${name}: no GPIO ${pin}`);
      if (pins.has(pin)) throw new Error(`espIdfBus: GPIO ${pin} is on two wires`);
      pins.add(pin);
    }
  }
  if (!Number.isInteger(i2cHz) || i2cHz < 10_000 || i2cHz > 400_000) throw new Error("espIdfBus: i2cHz is 10000 to 400000");
  return defineNativeModule({
    id: "pocket-bus",
    root: import.meta.dir,
    description: "Grove ports for drivers in TypeScript (globalThis.pocketBus)",
    depends: options.depends,
    espIdf: {
      components: ["components/pocket_bus"],
      requires: ["pocket_bus"],
      sdkconfig: [
        `CONFIG_POCKET_BUS_PORTS="${ports.map(([name, [yellow, white]]) => `${name}:${yellow},${white}`).join(";")}"`,
        `CONFIG_POCKET_BUS_I2C_HZ=${i2cHz}`,
      ],
    },
    hooks: { headers: ["pocket_bus.h"], init: "pocket_bus_init", onGuestReady: "pocket_bus_on_guest_ready" },
  });
}
