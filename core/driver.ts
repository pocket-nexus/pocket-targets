// Driver interfaces: typed device contracts between board code and applications.
//
// A driver interface names one device function (battery, backlight, tone, …)
// and states its surface in three parts:
//   - `state`:   latest-value properties the provider publishes (board -> app)
//   - `events`:  one-shot notifications the provider posts (board -> app)
//   - `methods`: commands the application calls (app -> board)
//
// An interface says nothing about the hardware, the SDK or the OS. A provider
// implements it: a native module (C, through the device bridge) or JS code in
// the guest (`@pocketjs/targets/drivers/runtime`). The application codes
// against the interface and runs unchanged on every target that provides it.
//
// This file is build-time only: no `@pocketjs/framework` import.

export const POCKET_DRIVER_INTERFACE_KIND = "pocket-driver-interface/1" as const;
export const POCKET_DRIVER_BINDING_KIND = "pocket-driver-binding/1" as const;

/** Bridge field holding the space-separated `<instance>@<version>` list of native providers. */
export const DRIVER_REGISTRY_FIELD = "pocket_drivers";

/** Types a state property can hold; identical to the device bridge field kinds. */
export type DriverValueKind = "i32" | "u32" | "f32" | "f64" | "bool" | "string" | "f32[]" | "i32[]";
/** Payload of an event. The bridge carries one number per event. */
export type DriverEventKind = "void" | "i32" | "f64" | "bool";
/** Types a method argument can hold. A `string` argument must be the last one. */
export type DriverArgKind = "i32" | "u32" | "f32" | "f64" | "bool" | "string";
/** One method argument written as `"<name>:<kind>"`, e.g. `"level:i32"`. */
export type DriverArg = `${string}:${DriverArgKind}`;

export interface DriverInterfaceSpec {
  readonly state?: Readonly<Record<string, DriverValueKind>>;
  readonly events?: Readonly<Record<string, DriverEventKind>>;
  readonly methods?: Readonly<Record<string, readonly DriverArg[]>>;
}

export interface DriverInterfaceHeader {
  /**
   * Interface id: lowerCamel segments joined by dots. The standard interfaces
   * have one segment (`battery`); vendor and product interfaces put their
   * namespace first (`sugarat.mic`). The last segment is the default instance
   * name. The capability is `driver.<id>`.
   */
  readonly id: string;
  /** Integer version. Raise it when a member changes meaning or is removed. */
  readonly version: number;
  readonly description?: string;
}

export interface DriverInterface<S extends DriverInterfaceSpec = DriverInterfaceSpec>
  extends DriverInterfaceHeader {
  readonly kind: typeof POCKET_DRIVER_INTERFACE_KIND;
  readonly state: NonNullable<S["state"]>;
  readonly events: NonNullable<S["events"]>;
  readonly methods: NonNullable<S["methods"]>;
}

/** One provided instance of an interface, declared in a native module's `drivers`. */
export interface DriverBinding<S extends DriverInterfaceSpec = DriverInterfaceSpec> {
  readonly kind: typeof POCKET_DRIVER_BINDING_KIND;
  readonly interface: DriverInterface<S>;
  /** Instance name: the wire prefix and the C symbol prefix. Defaults to the last segment of the interface id. */
  readonly name: string;
}

const NAME_RE = /^[a-z][A-Za-z0-9]*$/;
const INTERFACE_ID_RE = /^[a-z][A-Za-z0-9]*(?:\.[a-z][A-Za-z0-9]*)*$/;
const RESERVED_MEMBERS = new Set(["on", "instance", "available", "provider", "interface", "kind"]);
const VALUE_KINDS = new Set<string>(["i32", "u32", "f32", "f64", "bool", "string", "f32[]", "i32[]"]);
const EVENT_KINDS = new Set<string>(["void", "i32", "f64", "bool"]);
const ARG_KINDS = new Set<string>(["i32", "u32", "f32", "f64", "bool", "string"]);
/** Bridge names hold at most 31 bytes (POCKET_BRIDGE_NAME_MAX). */
const WIRE_NAME_MAX = 31;
/** Numeric request arguments the bridge parses (POCKET_APP_REQUEST_ARGS_MAX). */
const REQUEST_ARGS_MAX = 8;

function checkName(value: string, label: string): void {
  if (typeof value !== "string" || !NAME_RE.test(value)) {
    throw new TypeError(`${label} must match ${NAME_RE}, got "${value}"`);
  }
}

/** Split `"level:i32"` into its name and kind. */
export function parseDriverArg(arg: string): { readonly name: string; readonly kind: DriverArgKind } {
  const colon = arg.lastIndexOf(":");
  const name = colon > 0 ? arg.slice(0, colon) : "";
  const kind = colon > 0 ? arg.slice(colon + 1) : "";
  if (!NAME_RE.test(name) || !ARG_KINDS.has(kind)) {
    throw new TypeError(`driver method argument must be "<name>:<kind>" with kind in ${[...ARG_KINDS].join("|")}, got "${arg}"`);
  }
  return { name, kind: kind as DriverArgKind };
}

/** Declare a driver interface. Member names share one namespace per interface. */
export function defineDriverInterface<const S extends DriverInterfaceSpec>(
  input: DriverInterfaceHeader & S,
): DriverInterface<S> {
  if (!input || typeof input !== "object") {
    throw new TypeError("defineDriverInterface expects an interface specification object");
  }
  if (typeof input.id !== "string" || !INTERFACE_ID_RE.test(input.id)) {
    throw new TypeError(`driver interface id must match ${INTERFACE_ID_RE}, got "${input.id}"`);
  }
  if (!Number.isInteger(input.version) || input.version < 1) {
    throw new TypeError(`driver interface "${input.id}" version must be a positive integer`);
  }
  const members = new Set<string>();
  const claim = (member: string, group: string) => {
    checkName(member, `driver interface "${input.id}" ${group} name`);
    if (RESERVED_MEMBERS.has(member)) {
      throw new TypeError(`driver interface "${input.id}": "${member}" is a reserved member name`);
    }
    if (members.has(member)) {
      throw new TypeError(`driver interface "${input.id}": member "${member}" is declared twice`);
    }
    members.add(member);
  };
  for (const [name, kind] of Object.entries(input.state ?? {})) {
    claim(name, "state");
    if (!VALUE_KINDS.has(kind)) throw new TypeError(`driver interface "${input.id}" state "${name}" has unknown kind "${kind}"`);
  }
  for (const [name, kind] of Object.entries(input.events ?? {})) {
    claim(name, "event");
    if (!EVENT_KINDS.has(kind)) throw new TypeError(`driver interface "${input.id}" event "${name}" has unknown kind "${kind}"`);
  }
  for (const [name, args] of Object.entries(input.methods ?? {})) {
    claim(name, "method");
    if (!Array.isArray(args)) throw new TypeError(`driver interface "${input.id}" method "${name}" must list its arguments`);
    const parsed = args.map(parseDriverArg);
    const argNames = new Set<string>();
    parsed.forEach((arg, index) => {
      if (argNames.has(arg.name)) throw new TypeError(`driver interface "${input.id}" method "${name}" repeats argument "${arg.name}"`);
      argNames.add(arg.name);
      if (arg.kind === "string" && index !== parsed.length - 1) {
        throw new TypeError(`driver interface "${input.id}" method "${name}": a string argument must be the last one`);
      }
    });
    if (parsed.filter((a) => a.kind !== "string").length > REQUEST_ARGS_MAX) {
      throw new TypeError(`driver interface "${input.id}" method "${name}" has more than ${REQUEST_ARGS_MAX} numeric arguments`);
    }
  }
  return Object.freeze({
    kind: POCKET_DRIVER_INTERFACE_KIND,
    id: input.id,
    version: input.version,
    ...(input.description ? { description: input.description } : {}),
    state: Object.freeze({ ...(input.state ?? {}) }),
    events: Object.freeze({ ...(input.events ?? {}) }),
    methods: Object.freeze(Object.fromEntries(Object.entries(input.methods ?? {}).map(([k, v]) => [k, Object.freeze([...v])]))),
  }) as unknown as DriverInterface<S>;
}

export function isDriverInterface(value: unknown): value is DriverInterface {
  return Boolean(value && typeof value === "object" && (value as { kind?: unknown }).kind === POCKET_DRIVER_INTERFACE_KIND);
}

export function isDriverBinding(value: unknown): value is DriverBinding {
  return Boolean(value && typeof value === "object" && (value as { kind?: unknown }).kind === POCKET_DRIVER_BINDING_KIND);
}

/** Bridge field name of a state property (`battery_level`). */
export function driverFieldName(instance: string, member: string): string {
  return `${instance}_${member}`;
}
/** Bridge event name of an event (`button_click`). */
export function driverEventName(instance: string, member: string): string {
  return `${instance}_${member}`;
}
/** First word of a method request (`backlight.setLevel`). */
export function driverRequestName(instance: string, method: string): string {
  return `${instance}.${method}`;
}

/** Default instance name of an interface: the last segment of its id (`sugarat.mic` -> `mic`). */
export function driverDefaultInstance(iface: Pick<DriverInterface, "id">): string {
  return iface.id.slice(iface.id.lastIndexOf(".") + 1);
}

/** Declare that a native module provides an instance of `iface`. */
export function provideDriver<S extends DriverInterfaceSpec>(
  iface: DriverInterface<S>,
  options: { readonly name?: string } = {},
): DriverBinding<S> {
  if (!isDriverInterface(iface)) {
    throw new TypeError("provideDriver expects an interface created with defineDriverInterface()");
  }
  const name = options.name ?? driverDefaultInstance(iface);
  checkName(name, "driver instance name");
  const members = [...Object.keys(iface.state), ...Object.keys(iface.events)];
  for (const member of members) {
    const wire = driverFieldName(name, member);
    if (wire.length > WIRE_NAME_MAX) {
      throw new TypeError(`driver "${name}": bridge name "${wire}" exceeds ${WIRE_NAME_MAX} bytes`);
    }
  }
  for (const method of Object.keys(iface.methods)) {
    const wire = driverRequestName(name, method);
    if (wire.length > WIRE_NAME_MAX) {
      throw new TypeError(`driver "${name}": request name "${wire}" exceeds ${WIRE_NAME_MAX} bytes`);
    }
  }
  return Object.freeze({ kind: POCKET_DRIVER_BINDING_KIND, interface: iface, name });
}

/** A binding together with the id of the module that provides it. */
export interface ResolvedDriver {
  readonly binding: DriverBinding;
  readonly provider: string;
}

/** Capability id a target gains when a composed module provides `iface`. */
export function driverCapability(iface: Pick<DriverInterface, "id">): string {
  return `driver.${iface.id}`;
}

/** Collect driver bindings from resolved modules; an instance name has one provider. */
export function collectDrivers(
  modules: readonly { readonly id: string; readonly drivers?: readonly DriverBinding[] }[],
): readonly ResolvedDriver[] {
  const byName = new Map<string, ResolvedDriver>();
  const out: ResolvedDriver[] = [];
  for (const mod of modules) {
    for (const binding of mod.drivers ?? []) {
      if (!isDriverBinding(binding)) {
        throw new TypeError(`native module "${mod.id}" lists a driver that was not created with provideDriver()`);
      }
      const existing = byName.get(binding.name);
      if (existing) {
        if (existing.provider === mod.id && existing.binding.interface === binding.interface) continue;
        throw new Error(
          `driver instance "${binding.name}" is provided by both "${existing.provider}" and "${mod.id}"`,
        );
      }
      const resolved = { binding, provider: mod.id };
      byName.set(binding.name, resolved);
      out.push(resolved);
    }
  }
  return out;
}

/** Bridge fields (typed) and AOT event bindings implied by the drivers. */
export function driverBridgeSpec(drivers: readonly ResolvedDriver[]): {
  readonly fields: Readonly<Record<string, DriverValueKind>>;
  readonly events: readonly { readonly event: string; readonly field: string; readonly op: "increment" | "set" }[];
} {
  const fields: Record<string, DriverValueKind> = {};
  const events: { event: string; field: string; op: "increment" | "set" }[] = [];
  if (drivers.length) fields[DRIVER_REGISTRY_FIELD] = "string";
  for (const { binding } of drivers) {
    for (const [member, kind] of Object.entries(binding.interface.state)) {
      fields[driverFieldName(binding.name, member)] = kind;
    }
    for (const [member, kind] of Object.entries(binding.interface.events)) {
      const wire = driverEventName(binding.name, member);
      // AOT: a void event counts into an i32 field of the same name; a valued
      // event stores its payload there.
      events.push({ event: wire, field: wire, op: kind === "void" ? "increment" : "set" });
    }
  }
  return { fields, events };
}

/** The `<instance>@<version>` list published in `pocket_drivers`. */
export function driverRegistryText(drivers: readonly ResolvedDriver[]): string {
  return drivers.map(({ binding }) => `${binding.name}@${binding.interface.version}`).join(" ");
}

// ----------------------------------------------------------------------------
// C glue
// ----------------------------------------------------------------------------

const C_VALUE_TYPE: Record<Exclude<DriverValueKind, "string" | "f32[]" | "i32[]">, string> = {
  i32: "int32_t",
  u32: "uint32_t",
  f32: "float",
  f64: "double",
  bool: "bool",
};
const C_ARG_TYPE: Record<Exclude<DriverArgKind, "string">, string> = C_VALUE_TYPE;

/** Header the generated C includes for `pocket_bridge_*` on each platform with a device bridge. */
export const DRIVER_BRIDGE_HEADERS: Readonly<Partial<Record<string, string>>> = {
  "esp-idf": "pocket_app/bridge.h",
  kindle: "pocket_kindle/bridge.h",
};

function publisher(instance: string, member: string, kind: DriverValueKind): string {
  const fn = `pocket_drv_${instance}_set_${member}`;
  const wire = JSON.stringify(driverFieldName(instance, member));
  switch (kind) {
    case "string":
      return `static inline void ${fn}(const char *value) { (void)pocket_bridge_set_text(${wire}, value); }`;
    case "f32[]":
    case "i32[]":
      return `static inline void ${fn}(const float *values, size_t count) { (void)pocket_bridge_set_array(${wire}, values, count); }`;
    case "bool":
      return `static inline void ${fn}(bool value) { (void)pocket_bridge_set_bool(${wire}, value); }`;
    default:
      return `static inline void ${fn}(${C_VALUE_TYPE[kind]} value) { (void)pocket_bridge_set_number(${wire}, (double)value); }`;
  }
}

function emitter(instance: string, member: string, kind: DriverEventKind): string {
  const fn = `pocket_drv_${instance}_emit_${member}`;
  const wire = JSON.stringify(driverEventName(instance, member));
  if (kind === "void") return `static inline void ${fn}(void) { (void)pocket_bridge_post_event(${wire}, 0.0); }`;
  if (kind === "bool") return `static inline void ${fn}(bool value) { (void)pocket_bridge_post_event(${wire}, value ? 1.0 : 0.0); }`;
  return `static inline void ${fn}(${C_VALUE_TYPE[kind]} value) { (void)pocket_bridge_post_event(${wire}, (double)value); }`;
}

function methodPrototype(instance: string, method: string, args: readonly DriverArg[]): string {
  const params = args.map(parseDriverArg).map((arg) =>
    arg.kind === "string" ? `const char *${arg.name}, size_t ${arg.name}_length` : `${C_ARG_TYPE[arg.kind]} ${arg.name}`,
  );
  return `void pocket_drv_${instance}_${method}(${params.length ? params.join(", ") : "void"});`;
}

/** `pocket_drivers_gen.h`: typed publishers and the method prototypes providers implement. */
export function generateDriverHeader(drivers: readonly ResolvedDriver[], platform: string): string {
  const bridgeHeader = DRIVER_BRIDGE_HEADERS[platform];
  if (!bridgeHeader) {
    throw new Error(`native drivers need the device bridge, which platform "${platform}" does not have`);
  }
  const lines = [
    "/* Generated by @pocketjs/targets; do not edit. */",
    "/* Driver glue: providers publish state with pocket_drv_<instance>_set_<member>,",
    " * post events with pocket_drv_<instance>_emit_<member>, and define one",
    " * pocket_drv_<instance>_<method> function per method below. The generated",
    " * request dispatcher calls those functions on the app task. */",
    "#pragma once",
    "#include <stdbool.h>",
    "#include <stddef.h>",
    "#include <stdint.h>",
    `#include "${bridgeHeader}"`,
    "",
    "#ifdef __cplusplus",
    'extern "C" {',
    "#endif",
    "",
    `#define POCKET_DRIVERS_REGISTRY ${JSON.stringify(driverRegistryText(drivers))}`,
    "",
  ];
  for (const { binding, provider } of drivers) {
    const iface = binding.interface;
    const name = binding.name;
    lines.push(`/* ${name}: interface "${iface.id}" v${iface.version}, provided by module "${provider}" */`);
    lines.push(`#define POCKET_DRV_${name.toUpperCase()}_VERSION ${iface.version}`);
    for (const [member, kind] of Object.entries(iface.state)) lines.push(publisher(name, member, kind));
    for (const [member, kind] of Object.entries(iface.events)) lines.push(emitter(name, member, kind));
    for (const [method, args] of Object.entries(iface.methods)) lines.push(methodPrototype(name, method, args));
    lines.push("");
  }
  lines.push("#ifdef __cplusplus", "}", "#endif", "");
  return lines.join("\n");
}

function methodCall(instance: string, method: string, args: readonly DriverArg[]): string[] {
  const parsed = args.map(parseDriverArg);
  const numeric = parsed.filter((a) => a.kind !== "string").length;
  const wire = driverRequestName(instance, method);
  const callArgs: string[] = [];
  let index = 0;
  for (const arg of parsed) {
    if (arg.kind === "string") {
      callArgs.push("tail", "tail_length");
    } else if (arg.kind === "bool") {
      callArgs.push(`request->args[${index++}] != 0.0`);
    } else {
      callArgs.push(`(${C_ARG_TYPE[arg.kind]})request->args[${index++}]`);
    }
  }
  const hasString = parsed.some((a) => a.kind === "string");
  return [
    `  if (pocket_drivers_name_is(request, ${JSON.stringify(wire)}, ${wire.length})) {`,
    ...(numeric ? [`    if (request->argc < ${numeric}) return true;`] : []),
    ...(hasString
      ? [
          "    size_t tail_length = 0;",
          `    const char *tail = pocket_drivers_tail(request, ${numeric}, &tail_length);`,
        ]
      : []),
    `    pocket_drv_${instance}_${method}(${callArgs.join(", ")});`,
    "    return true;",
    "  }",
  ];
}

/**
 * C source appended to `pocket_modules_gen.c`: the registry publication and
 * `pocket_drivers_dispatch`, which turns `<instance>.<method> <args>` requests
 * into typed calls. Returns true when the request named a driver method.
 */
export function generateDriverDispatchSource(drivers: readonly ResolvedDriver[]): string {
  const calls: string[] = [];
  for (const { binding } of drivers) {
    for (const [method, args] of Object.entries(binding.interface.methods)) {
      calls.push(...methodCall(binding.name, method, args));
    }
  }
  const needsTail = drivers.some(({ binding }) =>
    Object.values(binding.interface.methods).some((args) => args.some((a) => a.endsWith(":string"))),
  );
  return [
    "/* ---- driver glue (generated from driver interfaces) ---- */",
    "#include <string.h>",
    "",
    "static void pocket_drivers_publish_registry(void) {",
    `  (void)pocket_bridge_set_text(${JSON.stringify(DRIVER_REGISTRY_FIELD)}, POCKET_DRIVERS_REGISTRY);`,
    "}",
    "",
    "static bool pocket_drivers_name_is(const struct pocket_app_request *request, const char *name, size_t length) {",
    "  return request->name_length == length && memcmp(request->name, name, length) == 0;",
    "}",
    "",
    ...(needsTail
      ? [
          "/* The text after the request name and `skip` further words, without leading spaces. */",
          "static const char *pocket_drivers_tail(const struct pocket_app_request *request, size_t skip, size_t *length) {",
          "  const char *end = request->text + request->text_length;",
          "  const char *at = request->name + request->name_length;",
          "  for (size_t word = 0; word < skip; word++) {",
          "    while (at < end && (*at == ' ' || *at == '\\t')) at++;",
          "    while (at < end && *at != ' ' && *at != '\\t') at++;",
          "  }",
          "  if (at < end) at++; /* the one separator before the text */",
          "  *length = (size_t)(end - at);",
          "  return at;",
          "}",
          "",
        ]
      : []),
    "static bool pocket_drivers_dispatch(const struct pocket_app_request *request) {",
    "  if (!request || !request->name) return false;",
    ...calls,
    "  return false;",
    "}",
    "",
  ].join("\n");
}
