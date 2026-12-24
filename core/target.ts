// Composable target contract: a `PocketHostTarget` that exposes its resolved
// platform/modules and supports `.compose(options)` / `.syncAutolink(outDir)`.
import { createHash } from "node:crypto";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import type { PocketHostTarget } from "@pocketjs/framework/host-config";
import { generateAutolinkArtifacts, type AutolinkOptions } from "./codegen.ts";
import type { NativePlatformKind, PocketNativeModule } from "./module.ts";

export interface ComposableHostTarget<TComposeOptions = unknown> extends PocketHostTarget {
  readonly id: string;
  readonly platform: NativePlatformKind;
  readonly modules: readonly PocketNativeModule[];
  /** Return a new composed `PocketHostTarget` with extra modules or build overrides. */
  compose(options: TComposeOptions): ComposableHostTarget<TComposeOptions>;
  /** Alias for `compose`. */
  extend(options: TComposeOptions): ComposableHostTarget<TComposeOptions>;
  /**
   * Write Bare-mode autolink artifacts (`autolink.cmake`, `autolink_scons.py`,
   * `pocket_modules_gen.{h,c}`, merged Kconfig) into `outDir` so an external
   * native project (`idf.py`, `scons`, `west`, `cmake`, `cargo`) can include
   * this composed target directly.
   */
  syncAutolink(outDir: string, options?: AutolinkOptions): string[];
}

/** Write a file only when its bytes changed, preserving Ninja/Make/Cargo timestamps. */
export function writeFileIfChanged(path: string, content: string | Uint8Array): boolean {
  const bytes = typeof content === "string" ? Buffer.from(content) : content;
  try {
    if (readFileSync(path).equals(bytes)) return false;
  } catch {
    // file does not exist yet
  }
  mkdirSync(dirname(path), { recursive: true });
  writeFileSync(path, bytes);
  return true;
}

/** Materialize generated autolink files for a platform into `outDir`. */
export function writeAutolinkDirectory(
  modules: readonly PocketNativeModule[],
  platform: NativePlatformKind,
  outDir: string,
  options: AutolinkOptions = {},
): string[] {
  const dir = resolve(outDir);
  mkdirSync(dir, { recursive: true });
  const files = generateAutolinkArtifacts(modules, platform, options);
  const written: string[] = [];
  for (const [name, content] of files) {
    const target = join(dir, name);
    writeFileIfChanged(target, content);
    written.push(target);
  }
  return written;
}

/**
 * Derive a deterministic host-contract JSON file when composed modules add
 * capabilities (e.g. `"ui.mote"`) beyond the board's base `pocket.host.json`.
 * Returns `baseHostPath` unchanged when no new capabilities are contributed.
 */
export function resolveComposedHostPath(
  baseHostPath: string,
  extraCapabilities: readonly string[],
): string {
  if (!extraCapabilities.length) return baseHostPath;
  const raw = JSON.parse(readFileSync(baseHostPath, "utf8")) as {
    id?: string;
    capabilities?: string[];
    [key: string]: unknown;
  };
  const baseCaps = Array.isArray(raw.capabilities) ? raw.capabilities : [];
  const mergedSet = new Set<string>(baseCaps);
  let added = false;
  for (const cap of extraCapabilities) {
    if (!mergedSet.has(cap)) {
      mergedSet.add(cap);
      added = true;
    }
  }
  if (!added) return baseHostPath;
  const merged = { ...raw, capabilities: [...mergedSet] };
  const json = JSON.stringify(merged, null, 2) + "\n";
  const hash = createHash("sha256").update(json).digest("hex").slice(0, 12);
  const safeId = String(raw.id ?? "host").replace(/[^A-Za-z0-9_-]/g, "_");
  const outPath = join(tmpdir(), "pocket-targets-hosts", `${safeId}-${hash}.host.json`);
  writeFileIfChanged(outPath, json);
  return outPath;
}
