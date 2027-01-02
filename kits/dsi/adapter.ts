// Nintendo DSi target adapter: the PocketJS runtime on the ARM9, over the C SDK archive's CPU
// displays, as a generic runtime. `pocket build` makes the ROM with an empty bundle slot and a
// runtime directory (runtime.nds, runtime.json, pocket.host.json); `pocket pack --target
// nintendo-dsi` writes an application's bundle into the slot (repack.ts), one ROM per application.
//
// Native code joins the ROM as composed native modules (`defineNativeModule` with a `dsi` spec and
// `onGuestReady` hooks). `compose({ modules })` returns a target with more of them.
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { resolve } from "node:path";
import type { PocketHostTarget, RuntimeBuild, RuntimeBuildContext } from "@pocketjs/framework/host-config";
import { resolvePocketJsRoot } from "../../core/pocketjs-source.ts";
import { resolveModules, resolveModulePath, type PocketNativeModule } from "../../core/module.ts";
import { generateModuleDispatcher } from "../../core/codegen.ts";
import { writeFileIfChanged } from "../../core/target.ts";
import { buildDsiArchive, buildDsiRom, resolveDsiQuickJsSource } from "./native.ts";
import { DSI_RUNTIME_FILE, DSI_RUNTIME_TARGET, RUNTIME_MANIFEST, repackDsi } from "./repack.ts";

const RUNTIME_DIRECTORY = resolve(import.meta.dir, "runtime");
/** The host contract's file name in a runtime directory, as the framework writes it. */
const PROFILE_FILE = "pocket.host.json";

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

/** Write pocket_modules_gen.{h,c}: the dispatcher that calls each composed module's hooks. */
export function writeModuleDispatcher(modules: readonly PocketNativeModule[], directory: string): void {
  const dispatcher = generateModuleDispatcher(modules);
  mkdirSync(directory, { recursive: true });
  writeFileIfChanged(resolve(directory, "pocket_modules_gen.h"), dispatcher.header);
  writeFileIfChanged(resolve(directory, "pocket_modules_gen.c"), dispatcher.source);
}

/** The native modules of a composed set, as absolute host paths for the ROM's make. */
export function moduleInputs(modules: readonly PocketNativeModule[]): { sources: string[]; includes: string[]; cflags: string[] } {
  const sources: string[] = [];
  const includes: string[] = [];
  const cflags: string[] = [];
  for (const mod of modules) {
    const spec = mod.dsi;
    if (!spec) continue;
    for (const path of spec.sources ?? []) sources.push(resolveModulePath(mod, path));
    for (const path of spec.includeDirs ?? []) includes.push(resolveModulePath(mod, path));
    cflags.push(...(spec.cflags ?? []));
    for (const [key, value] of Object.entries(spec.defines ?? {})) cflags.push(`-D${key}=${value}`);
  }
  return { sources, includes, cflags };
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
    hostDirectory: resolve(spec.root, "host"), profileDirectory: outdir, rom, context,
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
    target: DSI_RUNTIME_TARGET,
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
  const modules = resolveModules(spec.modules ?? []);
  const runtimeSources = readdirSync(RUNTIME_DIRECTORY)
    .filter(name => /\.[ch]$/.test(name))
    .map(name => resolve(RUNTIME_DIRECTORY, name));
  const buildFor = (composed: readonly PocketNativeModule[], profile: boolean): RuntimeBuild => ({
    hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
    steps: { kind: "compilerOnly" },
    artifact: "{outdir}/runtime",
    sourceInputs: [
      ...runtimeSources,
      resolve(RUNTIME_DIRECTORY, "../rom/Makefile"),
      resolve(spec.root, "host/main.c"),
      ...moduleInputs(composed).sources,
    ],
    genericRuntime: { repack: repackDsi, extension: ".nds" },
    async run(context: RuntimeBuildContext) {
      if (context.args.length) throw new Error("DSi generic runtime accepts no native overrides");
      await buildRuntime(spec, composed, context, profile);
    },
  });
  const targetFor = (composed: readonly PocketNativeModule[], profile: boolean): DsiHostTarget => {
    const target: PocketHostTarget = {
      kind: "pocket-host-target/1",
      host: resolve(spec.root, spec.host),
      title: spec.title,
      root: spec.root,
      build: buildFor(composed, profile),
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
  return targetFor(modules, false);
}
