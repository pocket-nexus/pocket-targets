// Nintendo DSi target adapter: the PocketJS runtime on the ARM9, over the C SDK archive's CPU
// displays, as a generic runtime. `pocket build` makes the ROM with an empty bundle slot and a
// runtime directory (runtime.nds, runtime.json, pocket.host.json); `pocket pack --target
// nintendo-dsi` writes an application's bundle into the slot (repack.ts), one ROM per application.
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { resolve } from "node:path";
import type { PocketHostTarget, RuntimeBuild, RuntimeBuildContext } from "@pocketjs/framework/host-config";
import { RUNTIME_MANIFEST, sha256Hex, type RuntimeManifest } from "@pocketjs/framework/repack";
import { resolvePocketJsRoot } from "../../core/index.ts";
import { buildDsiArchive, buildDsiRom, resolveDsiQuickJsSource } from "./native.ts";
import { DSI_RUNTIME_FILE, DSI_RUNTIME_TARGET, repackDsi } from "./repack.ts";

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
}

export interface DsiHostTarget extends PocketHostTarget {
  readonly id: string;
  readonly platform: "nintendo-dsi";
}

async function buildRuntime(spec: DsiTargetSpec, context: RuntimeBuildContext): Promise<void> {
  const pocketjsRoot = await resolvePocketJsRoot({ platform: "nintendo-dsi", projectDir: context.configDirectory });
  const outdir = resolve(context.outdir);
  const runtimeDirectory = resolve(outdir, "runtime");
  mkdirSync(runtimeDirectory, { recursive: true });
  const archive = await buildDsiArchive({ pocketjsRoot, outdir, context });
  const rom = resolve(runtimeDirectory, DSI_RUNTIME_FILE);
  await buildDsiRom({
    pocketjsRoot, outdir, archive, quickjsSource: resolveDsiQuickJsSource(),
    hostDirectory: resolve(spec.root, "host"), profileDirectory: outdir, rom, context,
  });
  // The host contract the build exported, beside the ROM: repack admits bundles against it.
  copyFileSync(resolve(outdir, PROFILE_FILE), resolve(runtimeDirectory, PROFILE_FILE));
  const profile = JSON.parse(readFileSync(resolve(runtimeDirectory, PROFILE_FILE), "utf8")) as { id: string; hostAbi: number };
  const files: Record<string, { bytes: number; sha256: string }> = {};
  for (const name of [DSI_RUNTIME_FILE, PROFILE_FILE]) {
    const bytes = new Uint8Array(readFileSync(resolve(runtimeDirectory, name)));
    files[name] = { bytes: bytes.length, sha256: await sha256Hex(bytes) };
  }
  const manifest: RuntimeManifest = {
    target: DSI_RUNTIME_TARGET,
    hostAbi: profile.hostAbi,
    pocketjs: pocketjsCommit(pocketjsRoot),
    profile: profile.id,
    profileHash: context.profileHash,
    files,
  };
  writeFileSync(resolve(runtimeDirectory, RUNTIME_MANIFEST), `${JSON.stringify(manifest, null, 2)}\n`);
}

/** The PocketJS checkout's HEAD; a source release in node_modules has no checkout to ask. */
function pocketjsCommit(root: string): string {
  if (!existsSync(resolve(root, ".git"))) return "unknown";
  const head = Bun.spawnSync(["git", "-C", root, "rev-parse", "HEAD"], { stdout: "pipe", stderr: "pipe" });
  return head.exitCode === 0 ? head.stdout.toString().trim() : "unknown";
}

/** The DSi host target: `pocket build` makes its generic runtime, `pocket pack` makes the ROM. */
export function createDsiTarget(spec: DsiTargetSpec): DsiHostTarget {
  const runtimeSources = readdirSync(RUNTIME_DIRECTORY)
    .filter(name => /\.[ch]$/.test(name))
    .map(name => resolve(RUNTIME_DIRECTORY, name));
  const build: RuntimeBuild = {
    hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
    steps: { kind: "compilerOnly" },
    artifact: "{outdir}/runtime",
    sourceInputs: [...runtimeSources, resolve(RUNTIME_DIRECTORY, "../rom/Makefile"), resolve(spec.root, "host/main.c")],
    genericRuntime: { repack: repackDsi, extension: ".nds" },
    async run(context: RuntimeBuildContext) {
      if (context.args.length) throw new Error("DSi generic runtime accepts no native overrides");
      await buildRuntime(spec, context);
    },
  };
  const target: PocketHostTarget = {
    kind: "pocket-host-target/1",
    host: resolve(spec.root, spec.host),
    title: spec.title,
    root: spec.root,
    build,
  };
  // `defineHostConfig()` rejects unknown keys, so these are not enumerable.
  return Object.defineProperties(target, {
    id: { value: spec.id },
    platform: { value: "nintendo-dsi" },
  }) as DsiHostTarget;
}
