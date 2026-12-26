import { createSignal } from "solid-js";
import { createMemo } from "@pocketjs/framework/solid/reactive";
import { abs, frames, idiv, imod, map, some, type i32 } from "@pocketjs/framework/solid/std";
import { clock_uptime, request } from "./device";

export interface Light {
  id: i32;
  on: boolean;
}

const SIZE: i32 = 5;

export const [lights, setLights] = createSignal<Light[]>([
  { id: 0, on: false }, { id: 1, on: false }, { id: 2, on: false }, { id: 3, on: false }, { id: 4, on: false },
  { id: 5, on: false }, { id: 6, on: false }, { id: 7, on: false }, { id: 8, on: false }, { id: 9, on: false },
  { id: 10, on: false }, { id: 11, on: false }, { id: 12, on: false }, { id: 13, on: false }, { id: 14, on: false },
  { id: 15, on: false }, { id: 16, on: false }, { id: 17, on: false }, { id: 18, on: false }, { id: 19, on: false },
  { id: 20, on: false }, { id: 21, on: false }, { id: 22, on: false }, { id: 23, on: false }, { id: 24, on: false },
]);
export const [taps, setTaps] = createSignal<i32>(0);
export const solved = createMemo<boolean>(() => taps() > 0 && !some(lights(), (light) => light.on));

/** The light itself and its neighbours above, below, left and right. */
function touches(a: i32, b: i32): boolean {
  return abs(imod(a, SIZE) - imod(b, SIZE)) + abs(idiv(a, SIZE) - idiv(b, SIZE)) <= 1;
}

function flip(id: i32): void {
  setLights(map(lights(), (light) => ({ id: light.id, on: touches(light.id, id) ? !light.on : light.on })));
}

export function tap(id: i32): void {
  if (solved()) return;
  flip(id);
  setTaps(taps() + 1);
}

/** Taps random lights of a dark board, so that every game has a solution. */
export function deal(): void {
  setLights(map(lights(), (light) => ({ id: light.id, on: false })));
  let random: i32 = imod(clock_uptime * 31 + taps() + 1, 65537);
  for (let i: i32 = 0; i < 8; i++) {
    random = imod(random * 75 + 74, 65537);
    flip(imod(random, SIZE * SIZE));
  }
  if (!some(lights(), (light) => light.on)) flip(12); // the taps cancelled each other
  setTaps(0);
}

export async function start(): Promise<void> {
  await frames(1); // the host has not filled clock_uptime before the first frame
  deal();
}

export function close(): void {
  request("app.close");
}
