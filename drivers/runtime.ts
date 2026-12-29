// Guest runtime for driver interfaces (JS mode). Imports @pocketjs/framework
// and solid-js at runtime; build-time code imports `@pocketjs/targets/drivers`.
//
//   // main.tsx
//   mount(() => {
//     connectDrivers();            // or connectDrivers(host) to keep a device.ts host
//     return <App />;
//   });
//
//   // anywhere in the app
//   const battery = useDriver(std.battery);
//   <Text>{battery.level()}%</Text>
//
// AOT builds do not execute this file. Their generated Rust host writes driver
// state into device.ts fields named `<instance>_<member>`; see the README.
import { createSignal } from "solid-js";
import { registerTexture } from "@pocketjs/framework";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import type { DeviceHost } from "../kits/esp-idf/bridge.ts";
import type { DriverInterface, DriverInterfaceSpec } from "../core/driver.ts";
import { pumpBus } from "./bus.ts";
import {
  DriverHub,
  type CellFactory,
  type DriverClient,
  type DriverContext,
  type DriverMethods,
  type ProvideJsOptions,
} from "./hub.ts";

export type { DriverClient, DriverContext, DriverMethods, DriverProviderKind, ProvideJsOptions } from "./hub.ts";

const solidCells: CellFactory = <T>(initial: T) => {
  const [get, set] = createSignal<T>(initial);
  return { get, set: (value: T) => void set(() => value) };
};

/** The realm's driver hub. Every client and JS provider registers here. */
export const driverHub = new DriverHub(solidCells);

/** The typed client of `iface`'s instance `name` (default: the last segment of the interface id). */
export function useDriver<S extends DriverInterfaceSpec>(
  iface: DriverInterface<S>,
  options: { readonly name?: string } = {},
): DriverClient<S> {
  return driverHub.client(iface, options.name);
}

/** Implement `iface` in JS. Returns a function that removes the provider. */
export function provideJsDriver<S extends DriverInterfaceSpec>(
  iface: DriverInterface<S>,
  factory: (context: DriverContext<S>) => DriverMethods<S>,
  options?: ProvideJsOptions,
): () => void {
  return driverHub.provideJs(iface, factory, options);
}

let connected = false;

/**
 * Register the per-frame exchange with the board. Call once inside `mount()`.
 * It replaces `connectDevice(host)`: names that belong to no driver go to
 * `legacy`, and `legacy.takeRequests()` is drained after the driver requests.
 */
export function connectDrivers(legacy?: DeviceHost): void {
  if (connected) throw new Error("connectDrivers() was already called");
  connected = true;
  onFrame(() => {
    pumpBus();
    const bridge = globalThis.pocketDevice;
    if (!bridge) {
      driverHub.takeRequests(); // no board: nothing can serve native requests
      if (legacy) legacy.takeRequests();
      return;
    }
    bridge.textures(registerTexture);
    bridge.sync(
      (name, value) => void (driverHub.number(name, value) || legacy?.hostNumber(name, value)),
      (name, value) => void (driverHub.text(name, value) || legacy?.hostText(name, value)),
      (name, values) => void (driverHub.array(name, values) || legacy?.hostArray(name, values)),
      (name, value) => void (driverHub.event(name, value) || legacy?.hostEvent(name, value)),
    );
    for (const request of driverHub.takeRequests()) bridge.request(request);
    if (legacy) for (const request of legacy.takeRequests()) bridge.request(request);
  });
}
