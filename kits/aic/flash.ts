// ArtInChip Luban-Lite flashing helper (`upgcmd`) for `pocket build --deploy`.
//
// Supported flags passed after `--`:
//   --port <path> / -p   UART0 device used to trigger `aicupg` (default: $AIC_PORT)
//   --baud <rate> / -b   UART0 baud rate for `aicupg` trigger (default: 115200)
//   --upgcmd <path>      Override `upgcmd` executable (default: $LUBAN_LITE_ROOT/tools/scripts/upgcmd)
//   --no-trigger         Do not write `aicupg` to UART0 (board is already in USB burn mode)
//   --no-reset           Do not run `upgcmd shcmd reset` after flashing
//   --dry-run            Print the `upgcmd` commands without flashing hardware
import { existsSync } from "node:fs";
import { join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";

export interface ParsedAicFlashArgs {
  readonly port?: string;
  readonly baud: number;
  readonly upgcmd?: string;
  readonly trigger: boolean;
  readonly reset: boolean;
  readonly dryRun: boolean;
}

export function parseAicFlashArgs(
  args: readonly string[],
  defaultBaud = 115200,
): ParsedAicFlashArgs {
  let port = process.env.AIC_PORT?.trim() || undefined;
  let baud = defaultBaud;
  let upgcmd = process.env.POCKET_AIC_UPGCMD?.trim() || undefined;
  let trigger = true;
  let reset = true;
  let dryRun = false;

  for (let i = 0; i < args.length; i++) {
    const arg = args[i]!;
    if (arg === "--dry-run") dryRun = true;
    else if (arg === "--no-trigger") trigger = false;
    else if (arg === "--no-reset") reset = false;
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
    } else if (arg === "--upgcmd") {
      upgcmd = args[++i];
      if (!upgcmd) throw new Error("--upgcmd requires a command path");
    } else if (arg.startsWith("--upgcmd=")) upgcmd = arg.slice(9);
    else throw new Error(`unknown aic deploy option: ${arg}`);
  }
  return { port, baud, upgcmd, trigger, reset, dryRun };
}

export function resolveUpgcmdCommand(explicit?: string, sdkRoot?: string): string {
  if (explicit) return explicit;
  const direct = Bun.which("upgcmd");
  if (direct) return direct;
  const candidates = [
    sdkRoot ? join(sdkRoot, "tools/scripts/upgcmd") : undefined,
    process.env.LUBAN_LITE_ROOT
      ? join(process.env.LUBAN_LITE_ROOT, "tools/scripts/upgcmd")
      : undefined,
    process.env.AIC_SDK ? join(process.env.AIC_SDK, "tools/scripts/upgcmd") : undefined,
  ];
  for (const cand of candidates) {
    if (cand && existsSync(cand)) return resolve(cand);
  }
  throw new Error(
    "upgcmd not found; set LUBAN_LITE_ROOT (uses tools/scripts/upgcmd) or pass --upgcmd",
  );
}

function sleepMs(ms: number): Promise<void> {
  return new Promise((r) => setTimeout(r, ms));
}

function queryUsbStage(upgcmd: string): string {
  const proc = Bun.spawnSync([upgcmd, "-l"], { stdout: "pipe", stderr: "pipe" });
  return proc.stdout ? new TextDecoder().decode(proc.stdout) : "";
}

async function waitForUsbStage(upgcmd: string, marker: string, timeoutMs: number): Promise<boolean> {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    if (queryUsbStage(upgcmd).includes(marker)) return true;
    await sleepMs(300);
  }
  return false;
}

function triggerUartAicupg(port: string, baud: number): void {
  const py = [
    "import serial, sys",
    "s = serial.Serial(sys.argv[1], int(sys.argv[2]), timeout=0.2)",
    "s.write(b'\\r\\naicupg\\r\\n')",
    "s.flush()",
    "s.close()",
  ].join("; ");
  const proc = Bun.spawnSync(["python3", "-c", py, port, String(baud)], {
    stdout: "pipe",
    stderr: "pipe",
  });
  if (proc.exitCode !== 0) {
    const err = proc.stderr ? new TextDecoder().decode(proc.stderr).trim() : "";
    throw new Error(`failed to send aicupg over ${port}: ${err || `exit ${proc.exitCode}`}`);
  }
}

/** Flash an ArtInChip Luban-Lite `.img` firmware package over USB via `upgcmd`. */
export async function deployAicBuild(
  context: RuntimeBuildContext,
  imagePath: string,
  defaults: { readonly sdkRoot?: string; readonly baud?: number } = {},
): Promise<void> {
  const parsed = parseAicFlashArgs(context.args, defaults.baud ?? 115200);
  const absImage = resolve(imagePath);
  if (!parsed.dryRun && !existsSync(absImage)) {
    throw new Error(`Luban-Lite build did not emit ${absImage}`);
  }

  const upgcmd = parsed.dryRun
    ? (parsed.upgcmd ?? "upgcmd")
    : resolveUpgcmdCommand(parsed.upgcmd, defaults.sdkRoot);
  const burnCmd = [upgcmd, "-p", "image", absImage];
  const resetCmd = [upgcmd, "shcmd", "reset"];

  if (parsed.dryRun) {
    if (parsed.trigger && parsed.port) {
      console.log(`dry-run: send 'aicupg' to ${parsed.port} @ ${parsed.baud}`);
    }
    console.log(`dry-run: ${burnCmd.join(" ")}`);
    if (parsed.reset) {
      console.log(`dry-run: ${resetCmd.join(" ")}`);
    }
    return;
  }

  if (!queryUsbStage(upgcmd).includes("Stage:")) {
    if (parsed.trigger && parsed.port) {
      triggerUartAicupg(parsed.port, parsed.baud);
      const ready = await waitForUsbStage(upgcmd, "Stage:", 6000);
      if (!ready) {
        throw new Error(
          `board did not enter USB upgrade mode after sending 'aicupg' on ${parsed.port}`,
        );
      }
    } else {
      throw new Error(
        "no ArtInChip USB upgrade device detected (`upgcmd -l`); enter U-Boot USB burn mode or pass --port <uart0>",
      );
    }
  }

  // Stage 0 loads updater.spl into PSRAM and re-enumerates as Stage 1; retry once
  // when `upgcmd -p image` returns early across the USB re-enumeration boundary.
  try {
    await context.run(burnCmd);
  } catch (firstErr) {
    const stage1 = await waitForUsbStage(upgcmd, "Stage: 1", 5000);
    if (!stage1) throw firstErr;
    await sleepMs(500);
    await context.run(burnCmd);
  }

  if (parsed.reset) {
    await context.run(resetCmd);
  }
}
