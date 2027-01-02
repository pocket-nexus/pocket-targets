// Nintendo DSi target adapter: the PocketJS runtime on the ARM9, over the C SDK archive's CPU
// displays, as a generic runtime. `pocket build` makes the ROM with an empty bundle slot and a
// runtime directory (runtime.nds, runtime.json, pocket.host.json); `pocket pack --target
// nintendo-dsi` writes an application's bundle into the slot (repack.ts), one ROM per application.
//
// Native code joins the ROM as composed native modules (`defineNativeModule` with a `dsi` spec and
// hooks). `compose({ modules })` returns a target with more of them. The ROM wires the hooks the
// DSi loop can run (`init`, `onGuestReady`, `beforeFrame`, `afterFrame`); compose() refuses the rest.
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { resolve } from "node:path";
import type { PocketHostTarget, RuntimeBuild, RuntimeBuildContext } from "@pocketjs/framework/host-config";
import { resolvePocketJsRoot } from "../../core/pocketjs-source.ts";
import { collectAssets, collectCapabilities, resolveModules, resolveModulePath, type PocketNativeModule } from "../../core/module.ts";
import { collectDrivers } from "../../core/driver.ts";
import { generateAutolinkArtifacts } from "../../core/codegen.ts";
import { resolveComposedHostPath, writeFileIfChanged } from "../../core/target.ts";
import { buildDsiArchive, buildDsiRom, resolveDsiQuickJsSource } from "./native.ts";
import { DSI_RUNTIME_FILE, DSI_RUNTIME_TARGET, RUNTIME_MANIFEST, repackDsi } from "./repack.ts";

const KIT_DIRECTORY = resolve(import.meta.dir);
const RUNTIME_DIRECTORY = resolve(KIT_DIRECTORY, "runtime");
/** The host contract's file name in a runtime directory, as the framework writes it. */
const PROFILE_FILE = "pocket.host.json";
/** The lifecycle hooks the DSi loop runs. Any other hook a module declares is refused. */
const SUPPORTED_HOOKS = ["init", "onGuestReady", "beforeFrame", "afterFrame"] as const;

export interface DsiTargetSpec {
  /** The host contract's id, the runtime's target in runtime.json. */
  readonly id: string;
  readonly title: string;
  /** Directory the host contract and the host's sources are relative to. */
  readonly root: string;
  /** The host contract, relative to `root`. */
  readonly host: string;
  /** Native modules composed into every ROM this target builds. */
  readonly modules?: readonly PocketNativeModule[];
}

export interface ComposeDsiOptions {
  /** Native modules added to the target's own. */
  readonly modules?: readonly PocketNativeModule[];
  /** Build the frame-timing overlay on the bottom screen (PROFILE=1). */
  readonly profile?: boolean;
}

export interface DsiHostTarget extends PocketHostTarget {
  readonly id: string;
  readonly platform: "nintendo-dsi";
  /** A target with more native modules. */
  compose(options: ComposeDsiOptions): DsiHostTarget;
}

/**
 * Refuses the module features the DSi ROM cannot run yet, with the module's name in the message, so
 * the error says what to remove. Drivers need a device bridge, assets need the pak baker, and the
 * other hooks need loop wiring the DSi host does not have.
 */
export function assertComposable(modules: readonly PocketNativeModule[]): void {
  for (const mod of modules) {
    const hooks = mod.hooks ?? {};
    const unsupported = Object.keys(hooks).filter(name => name !== "headers" && !(SUPPORTED_HOOKS as readonly string[]).includes(name) && hooks[name as keyof typeof hooks] !== undefined);
    if (unsupported.length) {
      throw new TypeError(`nintendo-dsi: module "${mod.id}" declares hooks the DSi loop does not run: ${unsupported.join(", ")}. Supported: ${SUPPORTED_HOOKS.join(", ")}.`);
    }
  }
  const drivers = collectDrivers(modules);
  if (drivers.length) {
    throw new TypeError(`nintendo-dsi: modules provide drivers (${drivers.map(d => d.provider).join(", ")}), which the DSi has no device bridge for.`);
  }
  const assets = collectAssets(modules);
  if (assets.length) {
    throw new TypeError(`nintendo-dsi: modules bake pak assets, which the DSi bundle slot does not carry.`);
  }
}

/** Write pocket_modules_gen.{h,c}: the dispatcher that calls each composed module's hooks. */
export function writeModuleDispatcher(modules: readonly PocketNativeModule[], directory: string): void {
  mkdirSync(directory, { recursive: true });
  for (const [name, content] of generateAutolinkArtifacts(modules, "dsi")) {
    writeFileIfChanged(resolve(directory, name), content);
  }
}

/**
 * The native modules of a composed set, as absolute host paths for the ROM's make. Each path appears
 * once, so two modules that name one source or directory do not repeat its rule or link it twice.
 */
export function moduleInputs(modules: readonly PocketNativeModule[]): { sources: string[]; includes: string[]; cflags: string[] } {
  const sources = new Set<string>();
  const includes = new Set<string>();
  const cflags = new Set<string>();
  for (const mod of modules) {
    const spec = mod.dsi;
    if (!spec) continue;
    for (const path of spec.sources ?? []) sources.add(resolveModulePath(mod, path));
    for (const path of spec.includeDirs ?? []) includes.add(resolveModulePath(mod, path));
    for (const flag of spec.cflags ?? []) cflags.add(flag);
    for (const [key, value] of Object.entries(spec.defines ?? {})) cflags.add(`-D${key}=${value}`);
  }
  return { sources: [...sources], includes: [...includes], cflags: [...cflags] };
}

async function buildRuntime(spec: DsiTargetSpec, modules: readonly PocketNativeModule[], context: RuntimeBuildContext, profile: boolean): Promise<void> {
  const pocketjsRoot = await resolvePocketJsRoot({ platform: "nintendo-dsi", projectDir: context.configDirectory });
  const outdir = resolve(context.outdir);
  const runtimeDirectory = resolve(outdir, "runtime");
  const generatedDirectory = resolve(outdir, "modules-gen");
  mkdirSync(runtimeDirectory, { recursive: true });
  writeModuleDispatcher(modules, generatedDirectory);
  const inputs = moduleInputs(modules);
  const archive = await buildDsiArchive({ pocketjsRoot, outdir, context });
  const rom = resolve(runtimeDirectory, DSI_RUNTIME_FILE);
  await buildDsiRom({
    pocketjsRoot, outdir, archive, quickjsSource: resolveDsiQuickJsSource(),
    hostDirectory: resolve(KIT_DIRECTORY, "../../targets/nintendo-dsi/host"), profileDirectory: outdir, rom, context,
    generatedDirectory, moduleSources: inputs.sources, moduleIncludes: inputs.includes,
    moduleFlags: inputs.cflags, profile,
  });
  // The host contract the build exported, beside the ROM: repack admits bundles against it.
  copyFileSync(resolve(outdir, PROFILE_FILE), resolve(runtimeDirectory, PROFILE_FILE));
  const profileDocument = JSON.parse(readFileSync(resolve(runtimeDirectory, PROFILE_FILE), "utf8")) as { id: string; hostAbi: number };
  const files: Record<string, { bytes: number; sha256: string }> = {};
  for (const name of [DSI_RUNTIME_FILE, PROFILE_FILE]) {
    const bytes = new Uint8Array(readFileSync(resolve(runtimeDirectory, name)));
    files[name] = { bytes: bytes.length, sha256: createHash("sha256").update(bytes).digest("hex") };
  }
  const manifest = {
    target: spec.id,
    hostAbi: profileDocument.hostAbi,
    pocketjs: pocketjsCommit(pocketjsRoot),
    profile: profileDocument.id,
    profileHash: context.profileHash,
    files,
  };
  writeFileSync(resolve(runtimeDirectory, RUNTIME_MANIFEST), `${JSON.stringify(manifest, null, 2)}\n`);
}

function pocketjsCommit(root: string): string {
  if (!existsSync(resolve(root, ".git"))) return "unknown";
  const head = Bun.spawnSync(["git", "-C", root, "rev-parse", "HEAD"], { stdout: "pipe", stderr: "pipe" });
  return head.exitCode === 0 ? head.stdout.toString().trim() : "unknown";
}

/** The DSi host target: `pocket build` makes its generic runtime, `pocket pack` makes the ROM. */
export function createDsiTarget(spec: DsiTargetSpec): DsiHostTarget {
  const base = resolve(spec.root, spec.host);
  const runtimeSources = readdirSync(RUNTIME_DIRECTORY)
    .filter(name => /\.[chS]$/.test(name))
    .map(name => resolve(RUNTIME_DIRECTORY, name));
  const targetFor = (composed: readonly PocketNativeModule[], profile: boolean): DsiHostTarget => {
    assertComposable(composed);
    const build: RuntimeBuild = {
      hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
      steps: { kind: "compilerOnly" },
      artifact: "{outdir}/runtime",
      sourceInputs: [
        ...runtimeSources,
        resolve(RUNTIME_DIRECTORY, "../rom/Makefile"),
        resolve(spec.root, "host/main.c"),
        ...moduleInputs(composed).sources,
      ],
      genericRuntime: { repack: input => repackDsi(input, spec.id), extension: ".nds" },
      async run(context: RuntimeBuildContext) {
        if (context.args.length) throw new Error("DSi generic runtime accepts no native overrides");
        await buildRuntime(spec, composed, context, profile);
      },
    };
    const target: PocketHostTarget = {
      kind: "pocket-host-target/1",
      // A composed target's capabilities are merged into a host contract of its own, as Kindle's are.
      host: resolveComposedHostPath(base, collectCapabilities(composed)),
      title: spec.title,
      root: spec.root,
      build,
    };
    // `defineHostConfig()` rejects unknown keys, so these are not enumerable.
    return Object.defineProperties(target, {
      id: { value: spec.id },
      platform: { value: "nintendo-dsi" },
      compose: {
        value: (options: ComposeDsiOptions) => targetFor(resolveModules([...composed, ...(options.modules ?? [])]), options.profile ?? profile),
      },
    }) as DsiHostTarget;
  };
  return targetFor(resolveModules(spec.modules ?? []), false);
}
