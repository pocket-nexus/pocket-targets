// Guest-side driver routing, independent of the UI framework.
//
// The hub owns one record per driver instance. A record is fed either by the
// native provider (bridge values named `<instance>_<member>`, requests named
// `<instance>.<method>`) or by a JS provider registered with `provideJs`.
// `runtime.ts` binds the hub to Solid signals and to the frame loop; tests
// drive it with plain cells.
import {
  DRIVER_REGISTRY_FIELD,
  driverEventName,
  driverDefaultInstance,
  driverFieldName,
  driverRequestName,
  isDriverInterface,
  parseDriverArg,
  type DriverArgKind,
  type DriverEventKind,
  type DriverInterface,
  type DriverInterfaceSpec,
  type DriverValueKind,
} from "../core/driver.ts";

// ---------------------------------------------------------------- types ----

type ValueOf<K> = K extends "bool"
  ? boolean
  : K extends "string"
    ? string
    : K extends "f32[]" | "i32[]"
      ? readonly number[]
      : number;
type ArgOf<A> = A extends `${string}:${infer K}` ? ValueOf<K> : never;
type ArgsOf<T> = T extends readonly unknown[] ? { -readonly [I in keyof T]: ArgOf<T[I]> } : never;
type EventValue<K> = K extends "void" ? undefined : ValueOf<K>;

type StateOf<S extends DriverInterfaceSpec> = NonNullable<S["state"]>;
type EventsOf<S extends DriverInterfaceSpec> = NonNullable<S["events"]>;
type MethodsOf<S extends DriverInterfaceSpec> = NonNullable<S["methods"]>;

/** Where an instance's state and method calls go. */
export type DriverProviderKind = "native" | "js" | "none";

/** The typed handle an application uses: `battery.level()`, `backlight.setLevel(80, true)`. */
export type DriverClient<S extends DriverInterfaceSpec> = {
  readonly [P in keyof StateOf<S>]: () => ValueOf<StateOf<S>[P]>;
} & {
  readonly [M in keyof MethodsOf<S>]: (...args: ArgsOf<MethodsOf<S>[M]>) => boolean;
} & {
  readonly instance: string;
  readonly interface: DriverInterface<S>;
  /** True when a native or JS provider serves this instance. */
  available(): boolean;
  provider(): DriverProviderKind;
  on<E extends keyof EventsOf<S> & string>(
    event: E,
    handler: (value: EventValue<EventsOf<S>[E]>) => void,
  ): () => void;
};

/** What a JS provider receives: it publishes state and events through it. */
export interface DriverContext<S extends DriverInterfaceSpec> {
  readonly instance: string;
  set<P extends keyof StateOf<S> & string>(member: P, value: ValueOf<StateOf<S>[P]>): void;
  emit<E extends keyof EventsOf<S> & string>(
    member: E,
    ...value: EventsOf<S>[E] extends "void" ? [] : [EventValue<EventsOf<S>[E]>]
  ): void;
}

/** The method implementations a JS provider returns. */
export type DriverMethods<S extends DriverInterfaceSpec> = {
  readonly [M in keyof MethodsOf<S>]: (...args: ArgsOf<MethodsOf<S>[M]>) => void;
};

export interface ProvideJsOptions {
  readonly name?: string;
  /**
   * `"fallback"` (default): used only when no native provider of the same
   * version serves the instance, as in desktop previews and simulators.
   * `"override"`: used even when a native provider exists.
   */
  readonly priority?: "fallback" | "override";
}

/** A reactive or plain value holder. */
export interface StateCell<T> {
  get(): T;
  set(value: T): void;
}
export type CellFactory = <T>(initial: T) => StateCell<T>;

/** Plain, non-reactive cells. */
export const plainCells: CellFactory = <T>(initial: T): StateCell<T> => {
  let value = initial;
  return { get: () => value, set: (next) => { value = next; } };
};

// --------------------------------------------------------------- values ----

function initialValue(kind: DriverValueKind): unknown {
  if (kind === "bool") return false;
  if (kind === "string") return "";
  if (kind === "f32[]" || kind === "i32[]") return [];
  return 0;
}

function coerceNumber(kind: DriverValueKind | DriverArgKind | DriverEventKind, value: number): number | boolean {
  if (kind === "bool") return value !== 0;
  if (kind === "i32") return Math.trunc(value) | 0;
  if (kind === "u32") return Math.trunc(value) >>> 0;
  return value;
}

function formatArg(kind: DriverArgKind, value: unknown, label: string): string {
  if (kind === "string") {
    if (typeof value !== "string") throw new TypeError(`${label} expects a string`);
    return value;
  }
  if (kind === "bool") {
    if (typeof value !== "boolean") throw new TypeError(`${label} expects a boolean`);
    return value ? "1" : "0";
  }
  if (typeof value !== "number" || !Number.isFinite(value)) throw new TypeError(`${label} expects a finite number`);
  if (kind === "i32") return String(Math.trunc(value) | 0);
  if (kind === "u32") return String(Math.trunc(value) >>> 0);
  return String(value);
}

// ------------------------------------------------------------------ hub ----

interface JsProvider {
  readonly methods: Record<string, (...args: unknown[]) => void>;
  readonly priority: "fallback" | "override";
}

interface InstanceRecord {
  readonly name: string;
  readonly iface: DriverInterface;
  readonly cells: Map<string, StateCell<unknown>>;
  readonly handlers: Map<string, Set<(value: unknown) => void>>;
  readonly provider: StateCell<DriverProviderKind>;
  js?: JsProvider;
  client?: DriverClient<DriverInterfaceSpec>;
}

export class DriverHub {
  private readonly records = new Map<string, InstanceRecord>();
  private readonly fields = new Map<string, { record: InstanceRecord; member: string }>();
  private readonly events = new Map<string, { record: InstanceRecord; member: string }>();
  /** Native providers announced in `pocket_drivers`: instance -> version. */
  private native = new Map<string, number>();
  private requests: string[] = [];
  /** Latest values of announced native instances that have no record yet. */
  private readonly unclaimed = new Map<string, unknown>();

  constructor(private readonly createCell: CellFactory = plainCells) {}

  /** The client for `iface`'s instance `name` (default: the last segment of the id). Repeated calls return the same object. */
  client<S extends DriverInterfaceSpec>(
    iface: DriverInterface<S>,
    name: string = driverDefaultInstance(iface),
  ): DriverClient<S> {
    const record = this.record(iface as unknown as DriverInterface, name);
    if (!record.client) record.client = this.buildClient(record, name);
    return record.client as unknown as DriverClient<S>;
  }

  /** Register a JS implementation of `iface`. Returns a function that removes it. */
  provideJs<S extends DriverInterfaceSpec>(
    iface: DriverInterface<S>,
    factory: (context: DriverContext<S>) => DriverMethods<S>,
    options: ProvideJsOptions = {},
  ): () => void {
    const name = options.name ?? driverDefaultInstance(iface);
    const record = this.record(iface as unknown as DriverInterface, name);
    if (record.js) throw new Error(`driver instance "${name}" already has a JS provider`);
    const context: DriverContext<S> = {
      instance: name,
      set: (member, value) => {
        const cell = record.cells.get(member);
        if (!cell) throw new TypeError(`driver "${name}" has no state "${member}"`);
        if (this.serving(record) === "js") cell.set(value);
      },
      emit: (member: string, ...value: unknown[]) => {
        if (!(member in record.iface.events)) throw new TypeError(`driver "${name}" has no event "${member}"`);
        if (this.serving(record) === "js") this.dispatchEvent(record, member, value[0]);
      },
    };
    const methods = factory(context) as unknown as Record<string, (...args: unknown[]) => void>;
    for (const method of Object.keys(record.iface.methods)) {
      if (typeof methods?.[method] !== "function") {
        throw new TypeError(`JS provider of "${name}" does not implement method "${method}"`);
      }
    }
    const provider: JsProvider = { methods, priority: options.priority ?? "fallback" };
    record.js = provider;
    this.refresh(record);
    return () => {
      if (record.js !== provider) return;
      record.js = undefined;
      this.refresh(record);
    };
  }

  // ---- bridge inbound: each returns true when the name belonged to a driver.

  number(name: string, value: number): boolean {
    const route = this.fields.get(name);
    if (!route) return this.hold(name, value);
    if (this.serving(route.record) !== "native") return true;
    const kind = route.record.iface.state[route.member]!;
    route.record.cells.get(route.member)!.set(coerceNumber(kind, value));
    return true;
  }

  text(name: string, value: string): boolean {
    if (name === DRIVER_REGISTRY_FIELD) {
      this.setRegistry(value);
      return true;
    }
    const route = this.fields.get(name);
    if (!route) return this.hold(name, value);
    if (this.serving(route.record) === "native") {
      route.record.cells.get(route.member)!.set(value);
    }
    return true;
  }

  array(name: string, values: readonly number[]): boolean {
    const route = this.fields.get(name);
    if (!route) return this.hold(name, [...values]);
    if (this.serving(route.record) === "native") {
      route.record.cells.get(route.member)!.set([...values]);
    }
    return true;
  }

  event(name: string, value: number): boolean {
    const route = this.events.get(name);
    if (!route) return this.native.has(name.slice(0, name.indexOf("_"))); // no listener: drop
    const kind = route.record.iface.events[route.member]!;
    if (this.serving(route.record) === "native") {
      this.dispatchEvent(route.record, route.member, kind === "void" ? undefined : coerceNumber(kind, value));
    }
    return true;
  }

  /** Request strings for native providers, in call order; the caller passes them to the bridge. */
  takeRequests(): string[] {
    const out = this.requests;
    this.requests = [];
    return out;
  }

  /** Native instances announced by the board, `instance -> version`. */
  nativeProviders(): ReadonlyMap<string, number> {
    return this.native;
  }

  // ---- internals

  /** Keep a value of an announced native instance until its record exists. */
  private hold(name: string, value: unknown): boolean {
    const cut = name.indexOf("_");
    if (cut <= 0 || !this.native.has(name.slice(0, cut))) return false;
    this.unclaimed.set(name, value);
    return true;
  }

  private record(iface: DriverInterface, name: string): InstanceRecord {
    if (!isDriverInterface(iface)) throw new TypeError("expected an interface created with defineDriverInterface()");
    const existing = this.records.get(name);
    if (existing) {
      if (existing.iface !== iface && (existing.iface.id !== iface.id || existing.iface.version !== iface.version)) {
        throw new Error(
          `driver instance "${name}" is ${existing.iface.id}@${existing.iface.version}, not ${iface.id}@${iface.version}`,
        );
      }
      return existing;
    }
    const record: InstanceRecord = {
      name,
      iface,
      cells: new Map(),
      handlers: new Map(),
      provider: this.createCell<DriverProviderKind>("none"),
    };
    const native = this.native.get(name) === iface.version;
    for (const [member, kind] of Object.entries(iface.state)) {
      const wire = driverFieldName(name, member);
      let initial = initialValue(kind);
      if (this.unclaimed.has(wire)) {
        const held = this.unclaimed.get(wire);
        this.unclaimed.delete(wire);
        if (native) initial = typeof held === "number" ? coerceNumber(kind, held) : held;
      }
      record.cells.set(member, this.createCell(initial));
      this.fields.set(wire, { record, member });
    }
    for (const member of Object.keys(iface.events)) {
      this.events.set(driverEventName(name, member), { record, member });
    }
    this.records.set(name, record);
    this.refresh(record);
    return record;
  }

  private serving(record: InstanceRecord): DriverProviderKind {
    if (record.js?.priority === "override") return "js";
    if (this.native.get(record.name) === record.iface.version) return "native";
    if (record.js) return "js";
    return "none";
  }

  private refresh(record: InstanceRecord): void {
    const next = this.serving(record);
    if (record.provider.get() !== next) record.provider.set(next);
  }

  private setRegistry(text: string): void {
    const next = new Map<string, number>();
    for (const entry of text.split(/\s+/)) {
      const at = entry.lastIndexOf("@");
      if (at <= 0) continue;
      const version = Number(entry.slice(at + 1));
      if (Number.isInteger(version)) next.set(entry.slice(0, at), version);
    }
    this.native = next;
    for (const record of this.records.values()) this.refresh(record);
  }

  private dispatchEvent(record: InstanceRecord, member: string, value: unknown): void {
    const handlers = record.handlers.get(member);
    if (!handlers) return;
    for (const handler of [...handlers]) handler(value);
  }

  private call(record: InstanceRecord, name: string, method: string, args: unknown[]): boolean {
    const spec = record.iface.methods[method]!.map(parseDriverArg);
    if (args.length !== spec.length) {
      throw new TypeError(`${name}.${method} expects ${spec.length} argument(s), got ${args.length}`);
    }
    const serving = this.serving(record);
    if (serving === "js") {
      record.js!.methods[method]!(...args);
      return true;
    }
    if (serving === "native") {
      const words = spec.map((arg, i) => formatArg(arg.kind, args[i], `${name}.${method}(${arg.name})`));
      this.requests.push([driverRequestName(name, method), ...words].join(" "));
      return true;
    }
    return false;
  }

  private buildClient(record: InstanceRecord, name: string): DriverClient<DriverInterfaceSpec> {
    const client: Record<string, unknown> = {
      instance: name,
      interface: record.iface,
      available: () => record.provider.get() !== "none",
      provider: () => record.provider.get(),
      on: (event: string, handler: (value: unknown) => void) => {
        if (!(event in record.iface.events)) throw new TypeError(`driver "${name}" has no event "${event}"`);
        let set = record.handlers.get(event);
        if (!set) record.handlers.set(event, (set = new Set()));
        set.add(handler);
        return () => set!.delete(handler);
      },
    };
    for (const member of Object.keys(record.iface.state)) {
      const cell = record.cells.get(member)!;
      client[member] = () => cell.get();
    }
    for (const method of Object.keys(record.iface.methods)) {
      client[method] = (...args: unknown[]) => this.call(record, name, method, args);
    }
    return Object.freeze(client) as unknown as DriverClient<DriverInterfaceSpec>;
  }
}
