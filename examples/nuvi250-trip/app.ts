import { createSignal } from "solid-js";
import { frames, idiv, imod, max, min, type i32 } from "@pocketjs/framework/solid/std";
import { clock_uptime, gps_fix, gps_speed, request } from "./device";

// The sum of km/h over the seconds, so 3600 is one kilometer. Integers do not
// lose the small steps of a long trip.
const [travelled, setTravelled] = createSignal<i32>(0);
const [moving, setMoving] = createSignal<i32>(0);
const [top, setTop] = createSignal<i32>(0);

export function reset(): void {
  setTravelled(0);
  setMoving(0);
  setTop(0);
}

export function close(): void {
  request("app.close");
}

/** Adds one sample per second. A task needs a loop with a bound; this one lasts for years. */
export async function record(): Promise<void> {
  await frames(1); // the host has not filled clock_uptime before the first frame
  let last: i32 = clock_uptime;
  for (let step: i32 = 0; step < 2147483647; step++) {
    await frames(3);
    const seconds: i32 = clock_uptime - last;
    last = clock_uptime;
    // Without a position the speed is unknown, so the trip pauses.
    if (seconds > 0 && gps_fix && gps_speed > 0) {
      setTravelled(travelled() + gps_speed * seconds);
      setMoving(moving() + seconds);
      setTop(max(top(), gps_speed));
    }
  }
}

function two(n: i32): string {
  return n < 10 ? `0${n}` : `${n}`;
}

export function hasFix(): boolean {
  return gps_fix;
}

export function speed(): i32 {
  return gps_fix ? gps_speed : 0;
}

/** Width of the bar: 304 pixels are 130 km/h. */
export function bar(): i32 {
  return idiv(min(speed(), 130) * 304, 130);
}

export function distance(): string {
  return `${idiv(travelled(), 3600)}.${idiv(imod(travelled(), 3600), 360)} km`;
}

export function average(): string {
  return `${moving() > 0 ? idiv(travelled(), moving()) : 0} km/h`;
}

export function fastest(): string {
  return `${top()} km/h`;
}

export function duration(): string {
  return `${idiv(moving(), 3600)}:${two(imod(idiv(moving(), 60), 60))}:${two(imod(moving(), 60))}`;
}
