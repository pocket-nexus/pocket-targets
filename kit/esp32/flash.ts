// ESP32 flashing adapter for `pocket pack --deploy` and `pocket build --deploy`.
//
// Supported flags passed after `--`:
//   --app-only           Write only the `pocket_app` partition (1-3s fast iteration)
//   --merged             Write the single merged image from 0x0 (erases nvs!)
//   --port <path>        Serial port (default: $ESPPORT or esptool auto-detect)
//   --baud <rate>        Baud rate (default: 460800)
//   --esptool <cmd>      Override esptool executable (default: auto-detect esptool / python -m esptool)
//   --dry-run            Print the exact esptool invocation without flashing hardware
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import type { PackDeployContext } from "@pocketjs/framework/host-config";
import { encodePartitionSlot } from "./partition-slot.ts";
import { FLASH_LAYOUT_FILE, parseFlashLayout } from "./repack.ts";

export interface Esp32FlashOptions {
  readonly defaultBaud?: number;
}

interface ParsedFlashArgs {
  readonly appOnly: boolean;
  readonly merged: boolean;
  readonly dryRun: boolean;
  readonly port?: string;
  readonly baud: number;
  readonly esptool?: string;
}

function parseArgs(args: readonly string[], defaultBaud: number): ParsedFlashArgs {
  let appOnly = false;
  let merged = false;
  let dryRun = false;
  let port = process.env.ESPPORT?.trim() || undefined;
  let baud = defaultBaud;
  let esptool = process.env.POCKET_ESPTOOL?.trim() || undefined;

  for (let i = 0; i < args.length; i++) {
    const arg = args[i]!;
    if (arg === "--app-only") appOnly = true;
    else if (arg === "--merged") merged = true;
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
    else throw new Error(`unknown esp32 flash option: ${arg}`);
  }
  if (appOnly && merged) throw new Error("choose either --app-only or --merged, not both");
  return { appOnly, merged, dryRun, port, baud, esptool };
}

/** Locate an installed esptool invocation (IDF python venv, PATH esptool, or python3 -m esptool). */
function resolveEsptool(explicit?: string): string[] {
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
  throw new Error("esptool not found; install esptool (`pip install esptool` or source ESP-IDF export.sh) or pass --esptool");
}

export function createEsp32Flasher(options: Esp32FlashOptions = {}) {
  const defaultBaud = options.defaultBaud ?? 460800;
  return async function deployEsp32(context: PackDeployContext): Promise<void> {
    const parsed = parseArgs(context.args, defaultBaud);
    const layoutBytes = context.runtime.get(FLASH_LAYOUT_FILE);
    if (!layoutBytes) {
      throw new Error(`esp32 deploy: runtime is missing ${FLASH_LAYOUT_FILE}`);
    }
    const layout = parseFlashLayout(layoutBytes);
    const cmd = resolveEsptool(parsed.esptool);
    const common = [
      "--chip", layout.chip,
      ...(parsed.port ? ["-p", parsed.port] : []),
      "-b", String(parsed.baud),
      "write_flash",
      ...(layout.flashMode ? ["--flash_mode", layout.flashMode] : []),
      ...(layout.flashFreq ? ["--flash_freq", layout.flashFreq] : []),
    ];

    if (parsed.merged) {
      const fullCommand = [...cmd, ...common, "0x0", context.output];
      if (parsed.dryRun) {
        console.log(`dry-run: ${fullCommand.join(" ")}`);
        return;
      }
      await context.run(fullCommand);
      return;
    }

    const staging = mkdtempSync(join(tmpdir(), "pocket-esp32-flash-"));
    try {
      const bundle = new Uint8Array(readFileSync(context.bundlePath));
      const slot = encodePartitionSlot(bundle, layout.appPartition.size);
      const slotFile = join(staging, `${layout.appPartition.name}.bin`);
      writeFileSync(slotFile, slot);

      const flashPairs: string[] = [];
      if (!parsed.appOnly) {
        for (const seg of layout.segments) {
          const bytes = context.runtime.get(seg.file);
          if (!bytes) throw new Error(`esp32 deploy: runtime is missing ${seg.file}`);
          const out = join(staging, seg.file.replace(/\//g, "_"));
          writeFileSync(out, bytes);
          flashPairs.push(`0x${seg.offset.toString(16)}`, out);
        }
      }
      flashPairs.push(`0x${layout.appPartition.offset.toString(16)}`, slotFile);

      const fullCommand = [...cmd, ...common, ...flashPairs];
      if (parsed.dryRun) {
        console.log(`dry-run: ${fullCommand.join(" ")}`);
        return;
      }
      await context.run(fullCommand);
    } finally {
      rmSync(staging, { recursive: true, force: true });
    }
  };
}
