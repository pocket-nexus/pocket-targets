import { push, type i32 } from "@pocketjs/framework/solid/std";

// The host fills these before each frame (targets/garmin-nuvi250/README.md).
export let clock_uptime: i32 = 0;
export let gps_fix: boolean = false;
export let gps_speed: i32 = 0;

/** The host takes these after each frame. */
export let requests: string[] = [];

export function request(text: string): void {
  push(requests, text);
}
