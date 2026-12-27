/* SPDX-License-Identifier: MIT */
// nüvi deployment for `pocket build --deploy`: copies the program to a device
// (or its SD card) that is mounted as USB storage.
//
// Supported flags passed after `--`:
//   --mount <dir> / -m   Storage root of the device or card (default: the only
//                        volume under /run/media/$USER, /media/$USER or
//                        /Volumes that has a `Garmin` directory)
//   --dry-run            Print the copy without writing to the device
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";

export interface ParsedNuviDeployArgs {
  readonly mount?: string;
  readonly dryRun: boolean;
}

export function parseNuviDeployArgs(args: readonly string[]): ParsedNuviDeployArgs {
  let mount: string | undefined;
  let dryRun = false;
  for (let i = 0; i < args.length; i++) {
    const arg = args[i]!;
    if (arg === "--dry-run") dryRun = true;
    else if (arg === "--mount" || arg === "-m" || arg.startsWith("--mount=")) {
      mount = arg.startsWith("--mount=") ? arg.slice(8) : args[++i];
      if (!mount) throw new Error("--mount requires the storage root of the nüvi or its SD card");
    } else throw new Error(`unknown nuvi deploy option: ${arg}`);
  }
  return { mount, dryRun };
}

const user = process.env.USER ?? "";
const MOUNT_PARENTS = [`/run/media/${user}`, `/media/${user}`, "/Volumes"];

/** Every mounted volume with a `Garmin` directory at its root. */
export function detectNuviMounts(parents: readonly string[] = MOUNT_PARENTS): string[] {
  const entries = (dir: string): string[] => {
    try {
      return readdirSync(dir);
    } catch {
      return [];
    }
  };
  return parents.flatMap((parent) => entries(parent).map((name) => join(parent, name))).filter((volume) => entries(volume).includes("Garmin"));
}

/** Copy `<outdir>/application/<output>.bin` to `Garmin/Apps` and read it back. */
export function deployNuviBuild(context: Pick<RuntimeBuildContext, "args" | "outdir" | "output">, parents?: readonly string[]): void {
  const { mount, dryRun } = parseNuviDeployArgs(context.args);
  const source = resolve(context.outdir, "application", `${context.output}.bin`);
  if (!existsSync(source)) throw new Error(`pocket build did not emit ${source}`);
  const found = mount ? [mount] : detectNuviMounts(parents);
  if (found.length > 1) throw new Error(`more than one Garmin volume is mounted, choose one with --mount: ${found.join(", ")}`);
  const root = found[0] ?? (dryRun ? "<nuvi>" : undefined);
  if (!root) throw new Error("no nüvi storage is mounted: connect the device in storage mode, or pass --mount <dir>");
  // Other volumes have no such directory; `Apps` itself is not on a stock device.
  if (!dryRun && !existsSync(join(root, "Garmin"))) throw new Error(`${root} has no Garmin directory`);
  const apps = join(root, "Garmin/Apps");
  const target = join(apps, `${context.output}.bin`);
  if (dryRun) {
    console.log(`dry-run: copy ${source} to ${target}`);
    return;
  }
  mkdirSync(apps, { recursive: true });
  copyFileSync(source, target);
  if (!readFileSync(target).equals(readFileSync(source))) throw new Error(`${target} differs from ${source} after the copy`);
  console.log(`✓ Copied ${target}`);
  console.log(`  Eject the device, then open Tools > ${context.output} behind the down arrow.`);
}
