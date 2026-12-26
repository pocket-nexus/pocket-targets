import { createSignal } from "solid-js";
import type { i32 } from "@pocketjs/framework/solid/std";
import {
  backlight_level, clock_day, clock_hour, clock_minute, clock_month, clock_second, clock_uptime, clock_year, gps_fix, gps_satellites, gps_speed, request,
} from "./device";

export const [taps, setTaps] = createSignal<i32>(0);

export function tap(): void {
  setTaps(taps() + 1);
}

export function close(): void {
  request("app.close");
}

/** One step of 10 percent. Below 10 the screen gets too dark to find the button again. */
export function dim(by: i32): void {
  const next: i32 = backlight_level + by;
  const level: i32 = next < 10 ? 10 : next > 100 ? 100 : next;
  request(`backlight.setLevel ${level}`);
}

function two(n: i32): string {
  return n < 10 ? `0${n}` : `${n}`;
}

// The view reads the device's fields through the model.
export function time(): string {
  return `${two(clock_hour)}:${two(clock_minute)}:${two(clock_second)}`;
}

export function date(): string {
  return `${clock_day}.${clock_month}.${clock_year}`;
}

export function uptime(): i32 {
  return clock_uptime;
}

export function hasFix(): boolean {
  return gps_fix;
}

export function gpsText(): string {
  return gps_fix ? `${gps_speed} km/h` : "Searching";
}

export function satellites(): i32 {
  return gps_satellites;
}

export function brightness(): i32 {
  return backlight_level;
}
