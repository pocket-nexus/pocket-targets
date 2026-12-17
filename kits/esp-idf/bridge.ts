// JS-mode half of the `pocket_app` device bridge.
// Call `connectDevice(host)` inside `mount()` in `main.tsx` (JS mode only).
// AOT builds never execute `main.tsx`: their generated Rust host writes the
// same `device.ts` fields directly through generated accessors.
import { registerTexture } from "@pocketjs/framework";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";

/** The realm namespace installed by `pocket_app` after JS boot. */
export interface DeviceNamespace {
  sync(
    number: (name: string, value: number) => void,
    text: (name: string, value: string) => void,
    array: (name: string, values: number[]) => void,
    event: (name: string, value: number) => void,
  ): number;
  request(text: string): boolean;
  textures(bind: (name: string, handle: number) => void): number;
  readonly mode: "js";
}

declare global {
  // eslint-disable-next-line no-var
  var pocketDevice: DeviceNamespace | undefined;
}

/** Root model exports (`app.ts`) forwarding to `device.ts`. */
export interface DeviceHost {
  hostNumber(name: string, value: number): void;
  hostText(name: string, value: string): void;
  hostArray(name: string, values: number[]): void;
  hostEvent(name: string, value: number): void;
  takeRequests(): string[];
}

/** Register the per-frame bridge. Call inside `mount()`, before returning the root view. */
export function connectDevice(host: DeviceHost): void {
  onFrame(() => {
    const bridge = globalThis.pocketDevice;
    if (!bridge) return;
    bridge.textures(registerTexture);
    bridge.sync(host.hostNumber, host.hostText, host.hostArray, host.hostEvent);
    for (const request of host.takeRequests()) bridge.request(request);
  });
}
