// The wires of a board's Grove ports, for drivers written in TypeScript.
//
// A host installs `globalThis.pocketBus` (BusNamespace): on a board the native
// component `pocket_bus` (kits/esp-idf/components/pocket_bus), in a simulator an
// object that answers for the parts. `submit` hands over one transaction and
// returns at once; its completion arrives with a later frame, so a driver never
// holds up the picture. Each port carries out its transactions in order.
//
// No @pocketjs/framework import. `unit.ts` builds unit drivers on this file.

/** What the two signal wires of a port can do. */
export type BusSignal = "i2c" | "gpio" | "adc" | "pwm" | "pixels";
/** The signal wires of a Grove plug. I2C: yellow is SDA and white is SCL. */
export const YELLOW = 0, WHITE = 1;
export type Wire = typeof YELLOW | typeof WHITE;

export interface BusPortInfo {
  /** The letter beside the socket: "A", "B", "C". */
  readonly name: string;
  readonly yellow: readonly BusSignal[];
  readonly white: readonly BusSignal[];
}

/** Operations of `submit`. All numbers are little endian. */
export const BusOp = {
  /** [address u8] + the script of `contracts/spec/worker.ts` (io.i2c): 1, steps u8, timeoutMs u16, then per step op u8 (1 read, 2 write, 3 receive), register u8, length u16, and the bytes of a write. Result: what was read, in order. */
  i2c: 1,
  /** [address u8, timeoutMs u16]: does anything acknowledge the address? */
  probe: 2,
  /** [wire u8, mode u8] mode: 0 input, 1 input with pull-up, 2 input with pull-down, 3 output */
  mode: 3,
  /** [wire u8] Result: [0 or 1] */
  read: 4,
  /** [wire u8, level u8] makes the wire an output */
  write: 5,
  /** [wire u8] Result: [millivolts u16] */
  adc: 6,
  /** [wire u8, hz u32, duty u16 of 65535]; hz 0 stops and leaves the wire low */
  pwm: 7,
  /** [wire u8, then the bytes as WS2812-type lights take them: green, red, blue] */
  pixels: 8,
  /** [hz u32] a steady tone from the audio codec behind the port; hz 0 is silence. The simulator carries it out; the boards answer `unsupported` until their firmware feeds the codec over I2S. */
  tone: 9,
} as const;

export const BusStatus = { ok: 0, /** nobody answered */ nack: -1, timeout: -2, /** the port or the wire cannot do it */ unsupported: -3, invalid: -4, /** too many waiting */ busy: -5 } as const;

/** A finished transaction. */
export interface BusCompletion { readonly id: number; readonly status: number; readonly data: Uint8Array }

/** `globalThis.pocketBus`. */
export interface BusNamespace {
  /** JSON of `BusPortInfo[]`. */
  readonly ports: string;
  /** Milliseconds since the start, never going back. */
  now(): number;
  /** Takes a copy of `payload` and returns the transaction's id (> 0), or a negative BusStatus when it was not accepted. */
  submit(port: string, op: number, payload: Uint8Array): number;
  /** The next finished transaction, or undefined. */
  take(): BusCompletion | undefined;
}
declare global {
  // eslint-disable-next-line no-var
  var pocketBus: BusNamespace | undefined;
}

export class BusError extends Error {
  constructor(readonly status: number, what: string) { super(`${what}: ${STATUS[status] ?? `status ${status}`}`); this.name = "BusError"; }
}
const STATUS: Record<number, string> = { [-1]: "no answer", [-2]: "timeout", [-3]: "this port cannot do that", [-4]: "invalid", [-5]: "too many transactions wait" };

// ---- I2C scripts, as in @pocketjs/framework/io/i2c -------------------------

export type I2cStep =
  | { readonly op: "read"; readonly register: number; readonly length: number }
  | { readonly op: "write"; readonly register: number; readonly data: readonly number[] }
  | { readonly op: "receive"; readonly length: number };
/** Writes the register byte, then reads `length` bytes after a repeated start. */
export const read = (register: number, length = 1): I2cStep => ({ op: "read", register, length });
/** Writes the register byte and the bytes. `write(0x24, 0x00)` sends the 16 bit command 0x2400. */
export const write = (register: number, ...data: number[]): I2cStep => ({ op: "write", register, data });
/** Reads `length` bytes without a register. */
export const receive = (length: number): I2cStep => ({ op: "receive", length });

const byte = (n: number, what: string) => { if (!Number.isInteger(n) || n < 0 || n > 255) throw new RangeError(`${what} is a byte, not ${n}`); return n; };
export function encodeI2c(address: number, steps: readonly I2cStep[], timeoutMs = 100): Uint8Array {
  if (!Number.isInteger(address) || address < 8 || address > 0x77) throw new RangeError(`an I2C address is 0x08 to 0x77, not ${address}`);
  if (!steps.length || steps.length > 255) throw new RangeError("a script has 1 to 255 steps");
  const out = [address, 1, steps.length, timeoutMs & 255, timeoutMs >> 8];
  for (const s of steps) {
    const length = s.op === "write" ? s.data.length : s.length;
    if (s.op !== "write" && length < 1) throw new RangeError("a read has at least one byte");
    out.push(s.op === "read" ? 1 : s.op === "write" ? 2 : 3, s.op === "receive" ? 0 : byte(s.register, "register"), length & 255, length >> 8);
    if (s.op === "write") for (const b of s.data) out.push(byte(b, "data"));
  }
  return Uint8Array.from(out);
}

// ---- transactions ----------------------------------------------------------

const waiting = new Map<number, { resolve(data: Uint8Array): void; reject(error: Error): void; what: string }>();
const sleeping: { until: number; wake(): void }[] = [];
let ticks = 0;
const now = () => globalThis.pocketBus?.now() ?? ticks * 16;

/** Hands finished transactions and sleeps to those who wait for them. `connectDrivers()` calls it once a frame. */
export function pumpBus(): void {
  ticks++;
  const bus = globalThis.pocketBus;
  for (let done = bus?.take(); done; done = bus!.take()) {
    const w = waiting.get(done.id);
    if (!w) continue;
    waiting.delete(done.id);
    if (done.status === BusStatus.ok) w.resolve(done.data); else w.reject(new BusError(done.status, w.what));
  }
  const at = now();
  for (let i = 0; i < sleeping.length; ) if (sleeping[i]!.until <= at) sleeping.splice(i, 1)[0]!.wake(); else i++;
}
export const sleep = (ms: number): Promise<void> => new Promise((wake) => void sleeping.push({ until: now() + ms, wake }));

/** Something with two wires: a port of the board, or a channel of a hub behind one. */
export interface BusPort {
  /** "A", or "A/3" behind a hub. */
  readonly name: string;
  transact(op: number, payload: Uint8Array): Promise<Uint8Array>;
}

export function busPorts(): readonly BusPortInfo[] {
  const text = globalThis.pocketBus?.ports;
  return text ? (JSON.parse(text) as BusPortInfo[]) : [];
}

const ports = new Map<string, BusPort>();
/** A port of the board by its letter. */
export function busPort(name: string): BusPort {
  let port = ports.get(name);
  if (!port) ports.set(name, (port = {
    name,
    transact: (op, payload) => new Promise((resolve, reject) => {
      const bus = globalThis.pocketBus;
      const id = bus ? bus.submit(name, op, payload) : BusStatus.unsupported;
      if (id > 0) waiting.set(id, { resolve, reject, what: `port ${name}` });
      else reject(new BusError(id || BusStatus.invalid, `port ${name}`));
    }),
  }));
  return port;
}

/** A chip on the I2C bus of a port. */
export class I2cDevice {
  constructor(readonly port: BusPort, readonly address: number) {}
  /** Carries out the steps as one transaction and resolves with the bytes read, in order. */
  run(...steps: I2cStep[]): Promise<Uint8Array> { return this.port.transact(BusOp.i2c, encodeI2c(this.address, steps)); }
  read(register: number, length = 1): Promise<Uint8Array> { return this.run(read(register, length)); }
  async write(register: number, ...data: number[]): Promise<void> { await this.run(write(register, ...data)); }
  async probe(): Promise<boolean> {
    try { await this.port.transact(BusOp.probe, Uint8Array.of(this.address, 20, 0)); return true; }
    catch (e) { if (e instanceof BusError && e.status === BusStatus.nack) return false; throw e; }
  }
}

/** One signal wire of a port. */
export class WireLine {
  constructor(readonly port: BusPort, readonly wire: Wire) {}
  async input(pull: "none" | "up" | "down" = "none"): Promise<void> { await this.port.transact(BusOp.mode, Uint8Array.of(this.wire, pull === "up" ? 1 : pull === "down" ? 2 : 0)); }
  async level(): Promise<boolean> { return (await this.port.transact(BusOp.read, Uint8Array.of(this.wire)))[0] === 1; }
  async set(high: boolean): Promise<void> { await this.port.transact(BusOp.write, Uint8Array.of(this.wire, high ? 1 : 0)); }
  async millivolts(): Promise<number> { const b = await this.port.transact(BusOp.adc, Uint8Array.of(this.wire)); return b[0]! | (b[1]! << 8); }
  /** `duty` is 0 to 1. */
  async pwm(hz: number, duty: number): Promise<void> {
    const h = Math.max(0, Math.round(hz)), d = Math.round(Math.min(1, Math.max(0, duty)) * 65535);
    await this.port.transact(BusOp.pwm, Uint8Array.of(this.wire, h & 255, (h >> 8) & 255, (h >> 16) & 255, (h >> 24) & 255, d & 255, d >> 8));
  }
  /** Colours as 0xRRGGBB, the light nearest to the board first. */
  async pixels(...colours: number[]): Promise<void> { await this.port.transact(BusOp.pixels, Uint8Array.of(this.wire, ...colours.flatMap((c) => [(c >> 8) & 255, (c >> 16) & 255, c & 255]))); }
}
