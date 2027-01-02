// Platform-agnostic composable native module definitions and DAG resolution.
//
// A `PocketNativeModule` describes one reusable native building block — a board
// BSP, a host runtime kit, an optional hardware peripheral service, or a
// product-local native plugin — distributed via npm/workspace packages and
// composed across build systems (ESP-IDF, SiFli SCons, CMake, Zephyr, Cargo).
import { isAbsolute, resolve } from "node:path";
import {
  collectDrivers,
  driverBridgeSpec,
  driverCapability,
  isDriverBinding,
  type DriverBinding,
} from "./driver.ts";

export const POCKET_NATIVE_MODULE_KIND = "pocket-native-module/1" as const;

export type NativePlatformKind = "esp-idf" | "sifli" | "aic" | "kindle" | "dsi" | "cmake" | "zephyr" | "cargo";

/** Lifecycle hooks a native module contributes to the composed firmware host. */
export interface ModuleHooks {
  /** Headers to `#include` before invoking the hook symbols below. */
  readonly headers?: readonly string[];
  /** Called once after board display/input bring-up and before `pocket_app_start`. Signature: `void fn(void)`. */
  readonly init?: string;
  /** Called once right after `pocket_app_start` succeeds. Signature: `void fn(pocket_app *app)`. */
  readonly onAppStart?: string;
  /** JS mode: called after QuickJS context creation and before guest evaluation. Signature: `void fn(void *context, struct JSContext *js_ctx)`. */
  readonly onGuestReady?: string;
  /** Called once per frame before the app ticks. Signature: `void fn(void *context)`. */
  readonly beforeFrame?: string;
  /** JS mode: called after `boot_deferred` / `advance` and before `present`. Signature: `int32_t fn(void *context, pocket_runtime *runtime)`. */
  readonly beforePresent?: string;
  /** Called once per frame after presentation. Signature: `void fn(void *context, int32_t status)`. */
  readonly afterFrame?: string;
  /** Called for each queued app request string. Signature: `void fn(void *context, const pocket_app_request *request)`. */
  readonly onRequest?: string;
  /** Polls held `POCKET_BTN_*` bits; results across modules are bitwise-OR'd. Signature: `uint32_t fn(void *context)`. */
  readonly buttons?: string;
}

export type BridgeFieldKind =
  | "i32"
  | "u32"
  | "f32"
  | "f64"
  | "bool"
  | "string"
  | "f32[]"
  | "i32[]";

/** Declarative event mapping for auto-generated AOT `DeviceApp::event` glue. */
export interface BridgeEventBinding {
  /** Bridge event name emitted via `pocket_bridge_post_event(name, value)`. */
  readonly event: string;
  /** Target `device.ts` field name (`device_<field>_mut()`). */
  readonly field: string;
  /**
   * How the numeric event payload updates `field`:
   * - `"increment"`: `*model.device_<field>_mut() += 1`
   * - `"add"`: `*model.device_<field>_mut() += event.number() as i32`
   * - `"set"`: `*model.device_<field>_mut() = event.number() as i32`
   * - `"push"`: `model.device_<field>_mut().push(event.number() as i32)`
   */
  readonly op: "increment" | "add" | "set" | "push";
}

/** Device-bridge schema exported by a module for JS typing and AOT codegen. */
export interface ModuleBridgeSpec {
  /** Field names (or name -> type map) written by this module into `device.ts`. */
  readonly fields?: readonly string[] | Readonly<Record<string, BridgeFieldKind>>;
  /** Declarative event bindings into `device.ts` fields. */
  readonly events?: readonly BridgeEventBinding[];
}

/** ESP-IDF build-system integration points (CMake + Kconfig + Component Registry). */
export interface EspIdfModuleSpec {
  /** ESP-IDF component directories (relative to `root` or absolute). */
  readonly components?: readonly string[];
  /** Component names required by the composed `main` component. */
  readonly requires?: readonly string[];
  /** `sdkconfig.defaults` files (relative to `root` or absolute). */
  readonly sdkconfigDefaults?: readonly string[];
  /** Inline Kconfig lines appended after `sdkconfigDefaults`. */
  readonly sdkconfig?: readonly string[];
  /** Custom partition table CSV path (relative to `root` or absolute). */
  readonly partitions?: string;
  /** Extra ESP Component Registry dependencies merged into `main/idf_component.yml`. */
  readonly idfDependencies?: Readonly<Record<string, string | Readonly<Record<string, unknown>>>>;
  /** Files embedded into the `main` component via `target_add_binary_data` or `EMBED_FILES`. */
  readonly embedFiles?: readonly string[];
  /** Extra environment variables passed to `idf.py` (e.g. `POCKET_MOTE_ROOT`). */
  readonly env?: Readonly<Record<string, string>>;
}

/** SiFli / RT-Thread SDK integration points (SCons + Kconfig + `proj.conf`). */
export interface SifliModuleSpec {
  /** Directories containing a `SConscript` file (relative to `root` or absolute). */
  readonly sconscripts?: readonly string[];
  /** Individual C/assembly source files compiled into the staged SiFli application. */
  readonly sources?: readonly string[];
  /** Extra C/C++ include directories (relative to `root` or absolute). */
  readonly includeDirs?: readonly string[];
  /** Extra C compiler flags appended when building module sources. */
  readonly ccflags?: readonly string[];
  /** Linker section ordering file (`-Wl,--section-ordering-file=...`, e.g. `sram.ld`). */
  readonly linkerOrderFile?: string;
  /** Linker script fragments that add sections to the SDK's script with `INSERT`. */
  readonly linkerScripts?: readonly string[];
  /** Kconfig files to source from the application Kconfig. */
  readonly kconfig?: readonly string[];
  /** `proj.conf` files or inline `CONFIG_...` lines. */
  readonly projConf?: readonly string[];
  /** Extra environment variables passed to `scons` (e.g. `POCKET_MOTE_ROOT`). */
  readonly env?: Readonly<Record<string, string>>;
}

/** ArtInChip Luban-Lite (RT-Thread) SDK integration points (SCons + Kconfig + defconfig). */
export interface AicModuleSpec {
  /** Directories containing a `SConscript` file (relative to `root` or absolute). */
  readonly sconscripts?: readonly string[];
  /** Individual C/assembly source files compiled into the Luban-Lite application. */
  readonly sources?: readonly string[];
  /** Extra C/C++ include directories (relative to `root` or absolute). */
  readonly includeDirs?: readonly string[];
  /** Extra C compiler flags appended when building module sources. */
  readonly ccflags?: readonly string[];
  /** Kconfig files to source from the application Kconfig. */
  readonly kconfig?: readonly string[];
  /** Defconfig files or inline `CONFIG_...` / `# CONFIG_... is not set` lines. */
  readonly defconfig?: readonly string[];
  /** Extra environment variables passed to `scons`. */
  readonly env?: Readonly<Record<string, string>>;
}

/** Kindle Linux E-Ink integration points (cross-compiled C11 + CMake/Zig). */
export interface KindleModuleSpec {
  /** C source files compiled into the Kindle host executable (relative to `root` or absolute). */
  readonly sources?: readonly string[];
  /** Public C include directories (relative to `root` or absolute). */
  readonly includeDirs?: readonly string[];
  /** Extra C compiler flags appended when compiling module sources. */
  readonly cflags?: readonly string[];
  /** Extra linker flags appended when linking the Kindle host executable. */
  readonly ldflags?: readonly string[];
  /** Compile-time preprocessor definitions (`-DKEY=VALUE`). */
  readonly defines?: Readonly<Record<string, string>>;
  /** Extra environment variables passed to the Kindle build commands. */
  readonly env?: Readonly<Record<string, string>>;
}

/** Nintendo DSi integration points (ARM9 C over libnds, built in the devkitARM container). */
export interface DsiModuleSpec {
  /** C source files compiled into the DSi ROM (relative to `root` or absolute). */
  readonly sources?: readonly string[];
  /** Public C include directories (relative to `root` or absolute). */
  readonly includeDirs?: readonly string[];
  /** Extra C compiler flags appended when compiling module sources. */
  readonly cflags?: readonly string[];
  /** Compile-time preprocessor definitions (`-DKEY=VALUE`). */
  readonly defines?: Readonly<Record<string, string>>;
}

/** Generic CMake integration points (HPM SDK, Pico SDK, Linux, handhelds). */
export interface CmakeModuleSpec {
  /** CMake subdirectories added via `add_subdirectory`. */
  readonly subdirectories?: readonly string[];
  /** CMake library targets linked into the host executable. */
  readonly linkTargets?: readonly string[];
  /** Public include directories. */
  readonly includeDirs?: readonly string[];
  /** CMake cache / compile definitions. */
  readonly definitions?: Readonly<Record<string, string>>;
}

/** Zephyr RTOS integration points (West + CMake + Kconfig + Devicetree). */
export interface ZephyrModuleSpec {
  /** Directories appended to `ZEPHYR_EXTRA_MODULES`. */
  readonly moduleDirs?: readonly string[];
  /** Kconfig `prj.conf` fragments (file paths or inline `CONFIG_...` lines). */
  readonly prjConf?: readonly string[];
  /** Devicetree `.overlay` files (relative to `root` or absolute). */
  readonly dtsOverlays?: readonly string[];
}

/** Rust / Cargo integration points (Embassy, AOT host crates). */
export interface CargoModuleSpec {
  /** Crate name -> path (relative to `root` or absolute). */
  readonly crates?: Readonly<Record<string, string>>;
  /** Cargo features enabled on the root firmware crate. */
  readonly features?: readonly string[];
}

/** One binary asset entry emitted by a build-time `.pak` asset baker. */
export interface ModulePakAssetInput {
  readonly key: string;
  readonly data: Uint8Array;
}

/** Build context passed to a module's `.pak` asset baker during compilation. */
export interface ModulePakAssetContext {
  readonly appDirectory: string;
  readonly configDirectory: string;
  readonly projectRoot: string;
  readonly target?: string;
  readonly rasterDensity: number;
  addInput(path: string): void;
  addOptionalInput(path: string): void;
  addModuleInputs(files: readonly string[], root?: string): Promise<void>;
}

/** Build-time hook that generates custom binary entries packed into `<app>.pak`. */
export type ModulePakAssetBaker = (
  context: ModulePakAssetContext,
) => readonly ModulePakAssetInput[] | Promise<readonly ModulePakAssetInput[]>;

export interface NativeModuleInput {
  readonly id: string;
  readonly root: string;
  readonly description?: string;
  readonly depends?: readonly PocketNativeModule[];
  /** PocketJS host contract capabilities contributed by this module (e.g. `"ui.mote"`). */
  readonly capabilities?: readonly string[];
  /** Build-time `.pak` asset bakers contributed by this module (e.g. 3D scene or Live2D packers). */
  readonly assets?: readonly ModulePakAssetBaker[];
  readonly hooks?: ModuleHooks;
  readonly bridge?: ModuleBridgeSpec;
  /**
   * Driver interfaces this module implements in native code (`provideDriver()`).
   * Their state fields and events join the bridge schema, `driver.<id>` joins
   * the host capabilities, and the generated `pocket_drivers_gen.h` declares
   * the typed publishers and the method functions the module defines.
   */
  readonly drivers?: readonly DriverBinding[];
  readonly espIdf?: EspIdfModuleSpec;
  readonly sifli?: SifliModuleSpec;
  readonly aic?: AicModuleSpec;
  readonly kindle?: KindleModuleSpec;
  readonly dsi?: DsiModuleSpec;
  readonly cmake?: CmakeModuleSpec;
  readonly zephyr?: ZephyrModuleSpec;
  readonly cargo?: CargoModuleSpec;
}

export interface PocketNativeModule extends NativeModuleInput {
  readonly kind: typeof POCKET_NATIVE_MODULE_KIND;
}

const MODULE_ID_RE = /^[a-z0-9][a-z0-9_-]*$/;
const C_IDENT_RE = /^[A-Za-z_][A-Za-z0-9_]*$/;

function validateIdent(value: string | undefined, label: string): void {
  if (value !== undefined && !C_IDENT_RE.test(value)) {
    throw new TypeError(`${label} must be a valid C identifier, got "${value}"`);
  }
}

export function isNativeModule(value: unknown): value is PocketNativeModule {
  return Boolean(
    value &&
      typeof value === "object" &&
      (value as { kind?: unknown }).kind === POCKET_NATIVE_MODULE_KIND,
  );
}

/** Declare a reusable, platform-agnostic native module for target composition. */
export function defineNativeModule(input: NativeModuleInput): PocketNativeModule {
  if (!input || typeof input !== "object") {
    throw new TypeError("defineNativeModule expects a module specification object");
  }
  if (!MODULE_ID_RE.test(input.id)) {
    throw new TypeError(`native module id must match ${MODULE_ID_RE}, got "${input.id}"`);
  }
  if (typeof input.root !== "string" || !input.root.trim()) {
    throw new TypeError(`native module "${input.id}" requires a non-empty root directory`);
  }
  if (input.hooks) {
    validateIdent(input.hooks.init, `${input.id}.hooks.init`);
    validateIdent(input.hooks.onAppStart, `${input.id}.hooks.onAppStart`);
    validateIdent(input.hooks.onGuestReady, `${input.id}.hooks.onGuestReady`);
    validateIdent(input.hooks.beforeFrame, `${input.id}.hooks.beforeFrame`);
    validateIdent(input.hooks.beforePresent, `${input.id}.hooks.beforePresent`);
    validateIdent(input.hooks.afterFrame, `${input.id}.hooks.afterFrame`);
    validateIdent(input.hooks.onRequest, `${input.id}.hooks.onRequest`);
    validateIdent(input.hooks.buttons, `${input.id}.hooks.buttons`);
  }
  if (input.depends) {
    for (const dep of input.depends) {
      if (!isNativeModule(dep)) {
        throw new TypeError(`native module "${input.id}" depends on an invalid module entry`);
      }
    }
  }
  if (input.drivers) {
    for (const binding of input.drivers) {
      if (!isDriverBinding(binding)) {
        throw new TypeError(`native module "${input.id}" drivers must be created with provideDriver()`);
      }
    }
    collectDrivers([input]);
  }
  if (input.assets) {
    for (const baker of input.assets) {
      if (typeof baker !== "function") {
        throw new TypeError(`native module "${input.id}" assets must contain baker functions`);
      }
    }
  }
  return Object.freeze({
    ...input,
    kind: POCKET_NATIVE_MODULE_KIND,
    root: resolve(input.root),
  });
}

/** Resolve a path relative to a native module's `root`. */
export function resolveModulePath(mod: Pick<PocketNativeModule, "root">, path: string): string {
  return isAbsolute(path) ? path : resolve(mod.root, path);
}

/**
 * Topologically resolve a list of native modules and their transitive `depends`.
 * Dependencies always precede dependents; duplicate `(id, root)` references are
 * deduplicated while conflicting IDs or dependency cycles throw deterministically.
 */
export function resolveModules(modules: readonly PocketNativeModule[]): readonly PocketNativeModule[] {
  const byId = new Map<string, PocketNativeModule>();
  const visiting = new Set<string>();
  const visited = new Set<string>();
  const ordered: PocketNativeModule[] = [];
  const stack: string[] = [];

  const visit = (mod: PocketNativeModule) => {
    if (!isNativeModule(mod)) {
      throw new TypeError("resolveModules expects PocketNativeModule entries created with defineNativeModule()");
    }
    const existing = byId.get(mod.id);
    if (existing && existing.root !== mod.root) {
      throw new Error(
        `conflicting native module id "${mod.id}": ${existing.root} vs ${mod.root}`,
      );
    }
    if (visited.has(mod.id)) return;
    if (visiting.has(mod.id)) {
      const cycleStart = stack.indexOf(mod.id);
      const cycle = [...stack.slice(cycleStart), mod.id].join(" -> ");
      throw new Error(`native module dependency cycle: ${cycle}`);
    }
    byId.set(mod.id, mod);
    visiting.add(mod.id);
    stack.push(mod.id);
    for (const dep of mod.depends ?? []) {
      visit(dep);
    }
    stack.pop();
    visiting.delete(mod.id);
    visited.add(mod.id);
    ordered.push(mod);
  };

  for (const mod of modules) {
    visit(mod);
  }
  return ordered;
}

export interface ResolvedBridgeSchema {
  readonly fields: readonly string[];
  readonly fieldTypes: Readonly<Record<string, BridgeFieldKind>>;
  readonly events: readonly BridgeEventBinding[];
}

/** Collect and deduplicate bridge field and event declarations across modules. */
export function collectBridgeSchema(
  modules: readonly PocketNativeModule[],
  extra?: ModuleBridgeSpec,
): ResolvedBridgeSchema {
  const fields: string[] = [];
  const fieldSet = new Set<string>();
  const fieldTypes: Record<string, BridgeFieldKind> = {};
  const events: BridgeEventBinding[] = [];
  const eventKeys = new Set<string>();

  const ingest = (spec: ModuleBridgeSpec | undefined, owner: string) => {
    if (!spec) return;
    if (spec.fields) {
      if (Array.isArray(spec.fields)) {
        for (const name of spec.fields) {
          if (!C_IDENT_RE.test(name)) {
            throw new TypeError(`${owner}: invalid bridge field name "${name}"`);
          }
          if (!fieldSet.has(name)) {
            fieldSet.add(name);
            fields.push(name);
          }
        }
      } else {
        for (const [name, kind] of Object.entries(
          spec.fields as Readonly<Record<string, BridgeFieldKind>>,
        )) {
          if (!C_IDENT_RE.test(name)) {
            throw new TypeError(`${owner}: invalid bridge field name "${name}"`);
          }
          if (fieldTypes[name] && fieldTypes[name] !== kind) {
            throw new Error(
              `conflicting bridge field type for "${name}": ${fieldTypes[name]} vs ${kind}`,
            );
          }
          fieldTypes[name] = kind;
          if (!fieldSet.has(name)) {
            fieldSet.add(name);
            fields.push(name);
          }
        }
      }
    }
    for (const ev of spec.events ?? []) {
      if (!C_IDENT_RE.test(ev.field)) {
        throw new TypeError(`${owner}: invalid bridge event target field "${ev.field}"`);
      }
      const key = `${ev.event}:${ev.field}:${ev.op}`;
      if (!eventKeys.has(key)) {
        eventKeys.add(key);
        events.push(ev);
      }
    }
  };

  for (const mod of modules) {
    ingest(mod.bridge, mod.id);
  }
  const drivers = collectDrivers(modules);
  if (drivers.length) ingest(driverBridgeSpec(drivers), "drivers");
  ingest(extra, "app");

  return { fields, fieldTypes, events };
}

/** Collect deduplicated PocketJS host capabilities contributed by composed modules. */
export function collectCapabilities(modules: readonly PocketNativeModule[]): readonly string[] {
  const seen = new Set<string>();
  const out: string[] = [];
  for (const mod of modules) {
    const caps = [
      ...(mod.capabilities ?? []),
      ...(mod.drivers ?? []).map((binding) => driverCapability(binding.interface)),
    ];
    for (const cap of caps) {
      if (!seen.has(cap)) {
        seen.add(cap);
        out.push(cap);
      }
    }
  }
  return out;
}

/** Collect deduplicated build-time `.pak` asset bakers contributed by composed modules. */
export function collectAssets(
  modules: readonly PocketNativeModule[],
): readonly ModulePakAssetBaker[] {
  const seen = new Set<ModulePakAssetBaker>();
  const out: ModulePakAssetBaker[] = [];
  for (const mod of modules) {
    for (const baker of mod.assets ?? []) {
      if (!seen.has(baker)) {
        seen.add(baker);
        out.push(baker);
      }
    }
  }
  return out;
}

/** Collect merged build-time environment variables from composed modules. */
export function collectModuleEnv(
  modules: readonly PocketNativeModule[],
  platform: "esp-idf" | "sifli" | "aic" | "kindle",
): Record<string, string> {
  const env: Record<string, string> = {};
  for (const mod of modules) {
    const spec =
      platform === "esp-idf"
        ? mod.espIdf
        : platform === "sifli"
          ? mod.sifli
          : platform === "aic"
            ? mod.aic
            : mod.kindle;
    if (spec?.env) {
      Object.assign(env, spec.env);
    }
  }
  return env;
}
