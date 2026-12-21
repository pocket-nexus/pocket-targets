#!/usr/bin/env bun
// Bare-mode autolink generator (`pocket-targets sync`):
//
// Reads a project's `pocket.host.config.ts` and materializes platform-native
// autolink manifests (`autolink.cmake`, `autolink_scons.py`, `sdkconfig.defaults`,
// `proj.conf`, `idf_component.yml`, `pocket_modules_gen.{h,c}`) into `--out` so
// external native projects (`idf.py`, `scons`, `west`, `cmake`, `cargo`) can
// consume `@pocketjs/targets` with a single include line.
//
// For ESP-IDF, SiFli and ArtInChip targets it also locates the PocketJS source
// tree (downloading the release of the installed @pocketjs/framework when no
// checkout is configured; see core/pocketjs-source.ts) and writes its path into
// `autolink.cmake` / `autolink_scons.py`.
//
// Usage:
//   bun tools/sync.ts [--config pocket.host.config.ts] [--target <id>] [--out .pocket-build/autolink]
import { dirname, resolve } from "node:path";
import { pathToFileURL } from "node:url";
import {
  POCKETJS_PLATFORM_PATHS,
  resolvePocketJsRoot,
  type ComposableHostTarget,
  type PocketJsSourcePlatform,
} from "../core/index.ts";

function isComposableTarget(value: unknown): value is ComposableHostTarget {
  return Boolean(
    value &&
      typeof value === "object" &&
      typeof (value as ComposableHostTarget).syncAutolink === "function" &&
      typeof (value as ComposableHostTarget).id === "string",
  );
}

const args = Bun.argv.slice(2);
let configPath = "pocket.host.config.ts";
let targetId: string | undefined;
let outDir: string | undefined;

for (let i = 0; i < args.length; i++) {
  const arg = args[i]!;
  if (arg === "--config" || arg === "-c") configPath = args[++i] ?? "";
  else if (arg === "--target" || arg === "-t") targetId = args[++i];
  else if (arg === "--out" || arg === "-o") outDir = args[++i];
  else throw new Error(`unknown option: ${arg}`);
}

const absConfig = resolve(configPath);
const loaded = (await import(pathToFileURL(absConfig).href)).default as {
  host?: unknown;
  hosts?: unknown[];
};
const entries = loaded?.hosts ?? (loaded?.host ? [loaded.host] : []);
const targets = entries.filter(isComposableTarget);

if (!targets.length) {
  throw new Error(`no ComposableHostTarget entries found in ${absConfig}`);
}

const selected = targetId ? targets.filter((t) => t.id === targetId) : targets;
if (!selected.length) {
  throw new Error(
    `target "${targetId}" not found in ${absConfig} (available: ${targets.map((t) => t.id).join(", ")})`,
  );
}

function needsPocketJsSource(platform: string): platform is PocketJsSourcePlatform {
  return Object.hasOwn(POCKETJS_PLATFORM_PATHS, platform);
}

const baseOut = resolve(outDir ?? ".pocket-build/autolink");
for (const target of selected) {
  const dir = selected.length === 1 && outDir ? baseOut : resolve(baseOut, target.id);
  const pocketjsRoot = needsPocketJsSource(target.platform)
    ? await resolvePocketJsRoot({ platform: target.platform, projectDir: dirname(absConfig) })
    : undefined;
  const written = target.syncAutolink(dir, { pocketjsRoot });
  console.log(`✓ ${target.id} (${target.platform}) -> ${dir} (${written.length} files)`);
  if (pocketjsRoot) console.log(`  POCKETJS_ROOT ${pocketjsRoot}`);
}
