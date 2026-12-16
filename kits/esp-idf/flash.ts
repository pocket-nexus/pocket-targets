// ESP-IDF flashing & merge-bin helper for `pocket build` / `pocket build --deploy`.
//
// Supported flags passed after `--`:
//   --port <path> / -p   Serial device (default: $ESPPORT or esptool auto-detect)
//   --baud <rate> / -b   Baud rate (default: 460800)
//   --merged             Write the single merged `.bin` at 0x0 (erases NVS!)
//   --esptool <cmd>      Override esptool executable
//   --dry-run            Print the esptool command without flashing hardware
import { existsSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";

export interface FlasherArgsJson {
  readonly write_flash_args?: readonly string[];
  readonly flash_settings?: {
    readonly flash_mode?: string;
    readonly flash_size?: string;
    readonly flash_freq?: string;
  };
  readonly flash_files?: Readonly<Record<string, string>>;
  readonly extra_esptool_args?: {
    readonly chip?: string;
    readonly before?: string;
    readonly after?: string;
  };
}

export interface ParsedFlashArgs {
  readonly merged: boolean;
  readonly dryRun: boolean;
  readonly port?: string;
  readonly baud: number;
  readonly esptool?: string;
}

export function parseEspIdfFlashArgs(
  args: readonly string[],
  defaultBaud = 460800,
): ParsedFlashArgs {
  let merged = false;
  let dryRun = false;
  let port = process.env.ESPPORT?.trim() || undefined;
  let baud = defaultBaud;
  let esptool = process.env.POCKET_ESPTOOL?.trim() || undefined;

  for (let i = 0; i < args.length; i++) {
    const arg = args[i]!;
    if (arg === "--merged") merged = true;
    else if (arg === "--dry-run") dryRun = true;
    else if (arg === "--port" || arg === "-p") {
      port = args[++i];
      if (!port) throw new Error("--port requires a serial device path");
    } else if (arg.startsWith("--port=")) port = arg.slice(7);
    else if (arg === "--baud" || arg === "-b") {
      const value = Number(args[++i]);
      if (!Number.isInteger(value) || value <= 0) throw new Error("--baud requires a positive integer");
      baud = value;
    } else if (arg.startsWith("--baud=")) {
      const value = Number(arg.slice(7));
      if (!Number.isInteger(value) || value <= 0) throw new Error("--baud requires a positive integer");
      baud = value;
    } else if (arg === "--esptool") {
      esptool = args[++i];
      if (!esptool) throw new Error("--esptool requires a command path");
    } else if (arg.startsWith("--esptool=")) esptool = arg.slice(10);
    else throw new Error(`unknown esp-idf deploy option: ${arg}`);
  }
  return { merged, dryRun, port, baud, esptool };
}

/** Locate an installed esptool invocation (explicit, PATH, IDF python venv, or python3). */
export function resolveEsptoolCommand(explicit?: string): string[] {
  if (explicit) return [explicit];
  const direct = Bun.which("esptool.py") ?? Bun.which("esptool");
  if (direct) return [direct];
  const idfPython = process.env.IDF_PYTHON_ENV_PATH
    ? join(process.env.IDF_PYTHON_ENV_PATH, "bin", "python")
    : undefined;
  if (idfPython && existsSync(idfPython)) return [idfPython, "-m", "esptool"];
  const home = process.env.HOME;
  if (home) {
    const espressifPyEnv = join(home, ".espressif", "python_env");
    if (existsSync(espressifPyEnv)) {
      const glob = new Bun.Glob("idf*_env/bin/python");
      const matches = [...glob.scanSync({ cwd: espressifPyEnv })].sort().reverse();
      if (matches[0]) return [join(espressifPyEnv, matches[0]), "-m", "esptool"];
    }
  }
  const py = Bun.which("python3") ?? Bun.which("python");
  if (py) return [py, "-m", "esptool"];
  throw new Error(
    "esptool not found; source ESP-IDF export.sh, install esptool, or pass --esptool",
  );
}

/** Read ESP-IDF's `flasher_args.json` and return sorted `(offset, absFile)` segments. */
export function readFlasherArgs(idfBuildDir: string): {
  readonly chip: string;
  readonly flashMode: string;
  readonly flashFreq: string;
  readonly flashSize: string;
  readonly segments: readonly { readonly offset: string; readonly file: string }[];
} {
  const path = join(idfBuildDir, "flasher_args.json");
  if (!existsSync(path)) {
    throw new Error(`ESP-IDF build did not emit ${path}`);
  }
  const parsed = JSON.parse(readFileSync(path, "utf8")) as FlasherArgsJson;
  const chip = parsed.extra_esptool_args?.chip ?? "esp32";
  const flashMode = parsed.flash_settings?.flash_mode ?? "dio";
  const flashFreq = parsed.flash_settings?.flash_freq ?? "80m";
  const flashSize = parsed.flash_settings?.flash_size ?? "16MB";
  const segments = Object.entries(parsed.flash_files ?? {})
    .map(([offset, rel]) => ({ offset, file: resolve(idfBuildDir, rel) }))
    .sort((a, b) => Number.parseInt(a.offset, 16) - Number.parseInt(b.offset, 16));
  if (!segments.length) {
    throw new Error(`no flash segments found in ${path}`);
  }
  return { chip, flashMode, flashFreq, flashSize, segments };
}

/** Merge built IDF segments into a single flashable `.bin` starting at offset `0x0`. */
export async function mergeEspIdfBinary(
  context: RuntimeBuildContext,
  idfBuildDir: string,
  outFile: string,
): Promise<void> {
  const info = readFlasherArgs(idfBuildDir);
  const esptool = resolveEsptoolCommand();
  const cmd = [
    ...esptool,
    "--chip",
    info.chip,
    "merge-bin",
    "-o",
    outFile,
    "--flash-mode",
    info.flashMode,
    "--flash-freq",
    info.flashFreq,
    "--flash-size",
    info.flashSize,
    ...info.segments.flatMap((s) => [s.offset, s.file]),
  ];
  await context.run(cmd, { cwd: idfBuildDir, env: { PYTHONDONTWRITEBYTECODE: "1" } });
}

/** Flash an ESP-IDF build produced by `kits/esp-idf/adapter.ts`. */
export async function deployEspIdfBuild(
  context: RuntimeBuildContext,
  idfBuildDir: string,
  mergedBinPath: string,
  defaultBaud = 460800,
): Promise<void> {
  const parsed = parseEspIdfFlashArgs(context.args, defaultBaud);
  const info = readFlasherArgs(idfBuildDir);
  const esptool = resolveEsptoolCommand(parsed.esptool);
  const baseArgs = [
    ...esptool,
    "--chip",
    info.chip,
    ...(parsed.port ? ["-p", parsed.port] : []),
    "-b",
    String(parsed.baud),
    "--before",
    "default-reset",
    "--after",
    "hard-reset",
    "write-flash",
    "--flash-mode",
    info.flashMode,
    "--flash-freq",
    info.flashFreq,
    "--flash-size",
    info.flashSize,
  ];
  const fullCommand = parsed.merged
    ? [...baseArgs, "0x0", mergedBinPath]
    : [...baseArgs, ...info.segments.flatMap((s) => [s.offset, s.file])];

  if (parsed.dryRun) {
    console.log(`dry-run: ${fullCommand.join(" ")}`);
    return;
  }
  await context.run(fullCommand, { cwd: idfBuildDir, env: { PYTHONDONTWRITEBYTECODE: "1" } });
}
