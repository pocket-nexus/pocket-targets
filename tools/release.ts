#!/usr/bin/env bun
// Package built board generic runtimes into a `pocket-runtime-release/1` directory.
//
// Usage:
//   bun tools/release.ts --version 0.1.0 --out dist/release \
//     --runtime m5stack-tab5=targets/m5stack-tab5/dist/runtime/runtime
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { prepareRuntimeRelease } from "@pocketjs/framework/runtime-release";

const args = Bun.argv.slice(2);
let version: string | undefined;
let revision: string | undefined;
let repository = "pocket-nexus/pocket-targets";
let pocketjs: string | undefined;
let out: string | undefined;
const runtimes: Record<string, string> = {};

function take(flag: string): string {
  const value = args.shift();
  if (!value) throw new Error(`${flag} requires a value`);
  return value;
}

while (args.length) {
  const arg = args.shift()!;
  if (arg === "--version") version = take(arg);
  else if (arg === "--revision") revision = take(arg);
  else if (arg === "--repository") repository = take(arg);
  else if (arg === "--pocketjs") pocketjs = take(arg);
  else if (arg === "--out") out = take(arg);
  else if (arg === "--runtime") {
    const pair = take(arg);
    const eq = pair.indexOf("=");
    if (eq <= 0 || eq === pair.length - 1) throw new Error("--runtime expects <target>=<runtime-dir>");
    runtimes[pair.slice(0, eq)] = resolve(pair.slice(eq + 1));
  } else {
    throw new Error(`unknown option: ${arg}`);
  }
}

if (!version) {
  const pkg = JSON.parse(readFileSync(new URL("../package.json", import.meta.url), "utf8")) as { version: string };
  version = pkg.version;
}
if (!revision) {
  const head = Bun.spawnSync(["git", "rev-parse", "HEAD"], { cwd: resolve(import.meta.dir, ".."), stdout: "pipe" });
  if (!head.success) throw new Error("unable to read Git HEAD; pass --revision <40-hex>");
  revision = head.stdout.toString().trim();
}
if (!out) throw new Error("pass --out <directory>");

const manifest = await prepareRuntimeRelease(
  { version, revision, repository, ...(pocketjs ? { pocketjs } : {}), runtimes },
  resolve(out),
);
console.log(`✓ Release ${manifest.version} (${Object.keys(manifest.runtimes).join(", ")}) -> ${resolve(out)}`);
