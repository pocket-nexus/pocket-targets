import { push, type i32 } from "@pocketjs/framework/solid/std";

/** Seconds since the device started, which the host fills before each frame. */
export let clock_uptime: i32 = 0;

/** The host takes these after each frame. */
export let requests: string[] = [];

export function request(text: string): void {
  push(requests, text);
}
