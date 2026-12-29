// Unit drivers: a part on a Grove port, driven in TypeScript.
//
//   export const relay = defineUnitDriver({
//     id: "m5stack.relay", title: "Unit Relay", signal: "gpio",
//     state: { closed: "bool" }, methods: { set: ["closed:bool"] },
//     start(port, ctx) {
//       const coil = port.wire(YELLOW);
//       return { begin: () => coil.set(false), methods: { set(closed) { ctx.set("closed", closed); return coil.set(closed); } } };
//     },
//   });
//
//   const door = useUnit(relay, { port: "B", name: "door" });   door.set(true)   door.online()
//
// A unit driver is a JS provider of a driver interface (README.md), so an application sees the same kind of client as for
// a native driver. What this file adds is the life of a part: it is looked for, started, read at its own pace, and looked
// for again after it was pulled out.
import { defineDriverInterface, driverDefaultInstance, type DriverArg, type DriverEventKind, type DriverInterface, type DriverValueKind } from "../core/driver.ts";
import { busPort, I2cDevice, sleep, WireLine, type BusPort, type BusSignal, type Wire } from "./bus.ts";
import type { DriverClient, DriverContext } from "./hub.ts";
import { provideJsDriver, useDriver } from "./runtime.ts";

export { BusError, BusOp, BusStatus, busPorts, I2cDevice, read, receive, sleep, WHITE, WireLine, write, YELLOW, type BusPort, type BusPortInfo, type BusSignal, type I2cStep, type Wire } from "./bus.ts";
export { glyph } from "./font.ts";

/** What a unit driver gets to work with. */
export class UnitPort {
  constructor(readonly bus: BusPort, private readonly address: number | undefined) {}
  /** The unit's chip: at the address it is set to, or at `address` for its second chip. */
  i2c(address = this.address): I2cDevice { if (address === undefined) throw new Error("this unit names no I2C address"); return new I2cDevice(this.bus, address); }
  wire(wire: Wire): WireLine { return new WireLine(this.bus, wire); }
}

type Values = Readonly<Record<string, DriverValueKind>>;
type Events = Readonly<Record<string, DriverEventKind>>;
type Methods = Readonly<Record<string, readonly DriverArg[]>>;
type Online = { readonly online: "bool" };
export type UnitSpec<S extends Values, E extends Events, M extends Methods> = { readonly state: S & Online; readonly events: E; readonly methods: M };
type ArgOf<A> = A extends `${string}:${infer K}` ? (K extends "bool" ? boolean : K extends "string" ? string : number) : never;
type ArgsOf<T> = T extends readonly unknown[] ? { -readonly [I in keyof T]: ArgOf<T[I]> } : never;
type UnitMethods<M extends Methods> = { readonly [K in keyof M]: (...args: ArgsOf<M[K]>) => void | Promise<void> };

export interface UnitSession<M extends Methods> {
  /** Finds the part and starts it. A rejection means that it is not there; it is asked again a second later. */
  begin?(): Promise<void>;
  /** Reads it once. */
  poll?(): Promise<void>;
  /** Milliseconds between two reads; 0 reads with every frame. Default 100. */
  readonly every?: number;
  /** Set when others plug into this unit: the port behind socket `channel`. */
  readonly channel?: (channel: number) => BusPort;
  readonly methods?: UnitMethods<M>;
}
export interface UnitDriver<S extends Values = Values, E extends Events = Events, M extends Methods = Methods> {
  readonly title: string;
  readonly interface: DriverInterface<UnitSpec<S, E, M>>;
  /** What it needs on the wires. */
  readonly signal: BusSignal;
  /** The addresses its chips answer to; the first is the one that `address` replaces. */
  readonly addresses: readonly number[];
  start(port: UnitPort, ctx: DriverContext<UnitSpec<S, E, M>>): UnitSession<M>;
}

export function defineUnitDriver<const S extends Values, const E extends Events = {}, const M extends Methods = {}>(input: {
  id: string; version?: number; title: string; signal: BusSignal; addresses?: readonly number[]; state: S; events?: E; methods?: M;
  start(port: UnitPort, ctx: DriverContext<UnitSpec<S, E, M>>): UnitSession<M>;
}): UnitDriver<S, E, M> {
  const iface = defineDriverInterface({ id: input.id, version: input.version ?? 1, description: input.title, state: { ...input.state, online: "bool" }, events: input.events ?? {}, methods: input.methods ?? {} });
  return Object.freeze({ title: input.title, interface: iface as unknown as DriverInterface<UnitSpec<S, E, M>>, signal: input.signal, addresses: input.addresses ?? [], start: input.start });
}

export type UnitClient<S extends Values, E extends Events, M extends Methods> = DriverClient<UnitSpec<S, E, M>> & {
  /** The port behind socket `channel` of a hub. */
  channel(channel: number): BusPort;
};

/** Starts the driver of a unit on a port and returns its client. `name` tells two of the same kind apart. */
export function useUnit<S extends Values, E extends Events, M extends Methods>(
  driver: UnitDriver<S, E, M>,
  options: { readonly port: string | BusPort; readonly name?: string; readonly address?: number },
): UnitClient<S, E, M> {
  const name = options.name ?? driverDefaultInstance(driver.interface);
  const bus = typeof options.port === "string" ? busPort(options.port) : options.port;
  let session!: UnitSession<M>, publish!: (online: boolean) => void, online = false, gone = 0;
  const fail = (e: unknown) => { gone++; if (online) console.warn(`${name}: ${(e as Error).message}`); online = false; publish(false); };
  provideJsDriver(driver.interface, (ctx) => {
    publish = (value) => ctx.set("online", value as never);
    session = driver.start(new UnitPort(bus, options.address ?? driver.addresses[0]), ctx);
    const methods: Record<string, (...args: unknown[]) => void> = {};
    for (const [key, run] of Object.entries(session.methods ?? {})) methods[key] = (...args) => {
      try { (run as (...a: unknown[]) => void | Promise<void>)(...args)?.catch(fail); } catch (e) { fail(e); }
    };
    return methods as never;
  }, { name, priority: "override" });
  void (async () => {
    for (;;) {
      const life = gone;
      try {
        await session.begin?.();
        online = true; publish(true);
        for (;;) {
          await session.poll?.();
          if (gone !== life) break;
          await sleep(session.poll ? (session.every ?? 100) : 250);
          if (gone !== life) break;
          if (!session.poll && driver.addresses.length && !(await new I2cDevice(bus, options.address ?? driver.addresses[0]!).probe())) throw new Error("no answer");
        }
      } catch (e) { fail(e); }
      await sleep(1000);
    }
  })();
  const client = useDriver(driver.interface, { name });
  return Object.freeze({ ...client, channel: (n: number) => { if (!session.channel) throw new Error(`${driver.title} has no sockets`); return session.channel(n); } }) as unknown as UnitClient<S, E, M>;
}
