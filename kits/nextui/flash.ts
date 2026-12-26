/* SPDX-License-Identifier: MIT */
// NextUI deployment for `pocket build --deploy`: copies the pak over adb.
//
// Supported flags passed after `--`:
//   --serial <id> / -s   Device of `adb devices` (default: the only one)
//   --dry-run            Print the commands without touching a device
import { existsSync } from "node:fs";
import { join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";

/** A file in every pak this kit builds; deployment replaces no other pak. */
export const PAK_MARKER = ".pocketjs-application";

export interface ParsedNextUiDeployArgs {
  readonly serial?: string;
  readonly dryRun: boolean;
}

export function parseNextUiDeployArgs(args: readonly string[]): ParsedNextUiDeployArgs {
  let serial: string | undefined;
  let dryRun = false;
  for (let i = 0; i < args.length; i++) {
    const arg = args[i]!;
    if (arg === "--dry-run") dryRun = true;
    else if (arg === "--serial" || arg === "-s" || arg.startsWith("--serial=")) {
      serial = arg.startsWith("--serial=") ? arg.slice(9) : args[++i];
      if (!serial || serial.startsWith("-")) throw new Error("--serial requires a device of `adb devices`");
    } else throw new Error(`unknown nextui deploy option: ${arg}`);
  }
  return { serial, dryRun };
}

const quote = (text: string): string => `'${text.replaceAll("'", "'\\''")}'`;

/**
 * Replace `Tools/<platform>/<output>.pak` on the device's SD card.
 * `args.txt` stays: it holds the owner's options for the program.
 */
export function renderNextUiInstallScript(params: { readonly pak: string; readonly staging: string }): string {
  const [pak, staging] = [quote(params.pak), quote(params.staging)];
  return [
    "set -e",
    `if [ -e ${pak} ] && [ ! -e ${pak}/${PAK_MARKER} ]; then rm -rf ${staging}; echo "refused: pocket build did not install ${params.pak}"; exit 1; fi`,
    `if [ -e ${pak}/args.txt ]; then cp ${pak}/args.txt ${staging}/; fi`,
    `rm -rf ${pak}`,
    `mv ${staging} ${pak}`,
    "sync",
    "echo installed",
  ].join("\n");
}

export async function deployNextUiBuild(
  context: Pick<RuntimeBuildContext, "args" | "outdir" | "output">,
  platform: string,
  /** Runs a command and returns what it printed (tests replace it). */
  run: (command: readonly string[]) => Promise<string> = capture,
): Promise<void> {
  const { serial, dryRun } = parseNextUiDeployArgs(context.args);
  const name = `${context.output}.pak`;
  const source = resolve(context.outdir, "application", name);
  if (!existsSync(join(source, PAK_MARKER))) throw new Error(`pocket build did not emit ${source}`);
  const adb = ["adb", ...(serial ? ["-s", serial] : [])];
  const tools = `/mnt/SDCARD/Tools/${platform}`;
  // Hidden from NextUI, and on the same file system as the pak.
  const staging = `${tools}/.${name}`;
  const prepare = [...adb, "shell", `rm -rf ${quote(staging)} && mkdir -p ${quote(tools)}`];
  const push = [...adb, "push", source, staging];
  const install = [...adb, "shell", renderNextUiInstallScript({ pak: `${tools}/${name}`, staging })];
  if (dryRun) {
    for (const command of [prepare, push, install]) console.log(`dry-run: ${command.join(" ")}`);
    return;
  }
  await run(prepare);
  await run(push);
  // adbd before Android 7 does not return the script's exit status.
  const output = await run(install);
  if (!/^installed\s*$/m.test(output)) throw new Error(`the pak was not installed: ${output.trim() || "no answer from the device"}`);
  console.log(`✓ Installed ${name} in ${tools}`);
  console.log(`  Open Tools > ${context.output} on the device. Menu quits.`);
}

async function capture(command: readonly string[]): Promise<string> {
  const child = Bun.spawn([...command], { stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, status] = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text(), child.exited]);
  if (status !== 0) throw new Error(`${command.slice(0, 2).join(" ")} failed: ${`${stdout}${stderr}`.trim()}`);
  return stdout;
}
