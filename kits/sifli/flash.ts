// SiFli flashing helper (`sftool`) for `pocket build --deploy`.
//
// Supported flags passed after `--`:
//   --port <path> / -p   Serial device (default: $SIFLI_PORT or $SFTOOL_PORT)
//   --baud <rate> / -b   Baud rate (default: 1000000)
//   --with-bootloader    Also flash bootloader/bootloader.bin from sftool_param.json
//   --sftool <cmd>       Override sftool executable
//   --dry-run            Print the sftool command without flashing hardware
import { existsSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";

export interface SftoolParamJson {
  readonly chip?: string;
  readonly memory?: string;
  readonly write_flash?: {
    readonly verify?: boolean;
    readonly files?: readonly { readonly path: string; readonly address: string }[];
  };
}

export interface ParsedSifliFlashArgs {
  readonly port?: string;
  readonly baud: number;
  readonly withBootloader: boolean;
  readonly dryRun: boolean;
  readonly sftool?: string;
}

export function parseSifliFlashArgs(
  args: readonly string[],
  defaultBaud = 1000000,
): ParsedSifliFlashArgs {
  let port = process.env.SIFLI_PORT?.trim() || process.env.SFTOOL_PORT?.trim() || undefined;
  let baud = defaultBaud;
  let withBootloader = false;
  let dryRun = false;
  let sftool = process.env.POCKET_SFTOOL?.trim() || undefined;

  for (let i = 0; i < args.length; i++) {
    const arg = args[i]!;
    if (arg === "--with-bootloader") withBootloader = true;
    else if (arg === "--dry-run") dryRun = true;
    else if (arg === "--port" || arg === "-p") {
      port = args[++i];
      if (!port) throw new Error("--port requires a serial device path");
    } else if (arg.startsWith("--port=")) port = arg.slice(7);
    else if (arg === "--baud" || arg === "-b") {
      const value = Number(args[++i]);
      if (!Number.isInteger(value) || value <= 0) {
        throw new Error("--baud requires a positive integer");
      }
      baud = value;
    } else if (arg.startsWith("--baud=")) {
      const value = Number(arg.slice(7));
      if (!Number.isInteger(value) || value <= 0) {
        throw new Error("--baud requires a positive integer");
      }
      baud = value;
    } else if (arg === "--sftool") {
      sftool = args[++i];
      if (!sftool) throw new Error("--sftool requires a command path");
    } else if (arg.startsWith("--sftool=")) sftool = arg.slice(9);
    else throw new Error(`unknown sifli deploy option: ${arg}`);
  }
  return { port, baud, withBootloader, dryRun, sftool };
}

export function resolveSftoolCommand(explicit?: string): string {
  if (explicit) return explicit;
  const direct = Bun.which("sftool");
  if (direct) return direct;
  const home = process.env.HOME;
  if (home) {
    const cargoBin = join(home, ".cargo", "bin", "sftool");
    if (existsSync(cargoBin)) return cargoBin;
  }
  throw new Error("sftool not found; install sftool (cargo install sftool) or pass --sftool");
}

/** Flash a SiFli SDK build produced by `kits/sifli/adapter.ts`. */
export async function deploySifliBuild(
  context: RuntimeBuildContext,
  sifliBuildDir: string,
  defaults: { readonly chip: string; readonly memory: string; readonly baud?: number },
): Promise<void> {
  const parsed = parseSifliFlashArgs(context.args, defaults.baud ?? 1000000);
  const paramPath = join(sifliBuildDir, "sftool_param.json");
  if (!existsSync(paramPath)) {
    throw new Error(`SiFli build did not emit ${paramPath}`);
  }
  const param = JSON.parse(readFileSync(paramPath, "utf8")) as SftoolParamJson;
  const chip = param.chip ?? defaults.chip;
  const memory = (param.memory ?? defaults.memory).toLowerCase();
  const entries = (param.write_flash?.files ?? []).filter((f) => {
    if (!parsed.withBootloader && f.path.includes("bootloader")) return false;
    return true;
  });
  if (!entries.length) {
    throw new Error(`no flash files found in ${paramPath}`);
  }
  if (!parsed.port && !parsed.dryRun) {
    throw new Error("SiFli deploy requires --port <serial-device> (or SIFLI_PORT)");
  }

  const sftool = parsed.dryRun ? (parsed.sftool ?? "sftool") : resolveSftoolCommand(parsed.sftool);
  const cmd = [
    sftool,
    "-c",
    chip,
    ...(parsed.port ? ["-p", parsed.port] : ["-p", "<port>"]),
    "-b",
    String(parsed.baud),
    "-m",
    memory,
    "write_flash",
    ...(param.write_flash?.verify === false ? [] : ["--verify"]),
    ...entries.map((e) => `${resolve(sifliBuildDir, e.path)}@${e.address}`),
  ];

  if (parsed.dryRun) {
    console.log(`dry-run: ${cmd.join(" ")}`);
    return;
  }
  await context.run(cmd, {
    cwd: sifliBuildDir,
    env: { PYTHONDONTWRITEBYTECODE: "1" },
  });
}
