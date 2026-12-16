// Build an ESP-IDF board's generic runtime and stage `runtime.json` +
// `flash-layout.json` beside its bootloader, partition table and app binaries.
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { basename, dirname, join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";
import { POCKET_BINDING_GENERATION, writeRuntimeManifest } from "@pocketjs/framework/runtime-release";
import { FLASH_LAYOUT_FILE, type Esp32FlashLayout, type Esp32FlashSegmentSpec } from "./repack.ts";

interface IdfFlasherArgs {
  readonly write_flash_args?: readonly string[];
  readonly flash_files: Readonly<Record<string, string>>;
  readonly extra_esptool_args: { readonly chip: string };
}

export interface Esp32BuildOptions {
  /** Firmware project directory relative to the board root (default: "firmware"). */
  readonly firmwareDir?: string;
  /** Partition name for the XIP `.pkb` bundle (default: "pocket_app"). */
  readonly appPartitionName?: string;
  /** Flash size in bytes (e.g. 16 * 1024 * 1024). */
  readonly flashSizeBytes: number;
  /** Offset and size of `pocket_app` in `partitions.csv`. */
  readonly appPartitionOffset: number;
  readonly appPartitionSize: number;
}

function parseFlashFlag(args: readonly string[] | undefined, ...flags: string[]): string | undefined {
  if (!args) return undefined;
  for (const flag of flags) {
    const idx = args.indexOf(flag);
    if (idx >= 0) return args[idx + 1];
  }
  return undefined;
}

/** Locate the PocketJS source checkout containing `platforms/esp-idf`. */
function resolvePocketJsRoot(boardRoot: string): string {
  const fromEnv = process.env.POCKETJS_ROOT?.trim() || process.env.POCKETJS_FRAMEWORK_ROOT?.trim();
  if (fromEnv && existsSync(join(fromEnv, "platforms/esp-idf/pocket_runtime"))) return resolve(fromEnv);
  for (const candidate of [
    resolve(boardRoot, "../../vendor/pocketjs"),
    resolve(boardRoot, "../../../pocketjs"),
  ]) {
    if (existsSync(join(candidate, "platforms/esp-idf/pocket_runtime"))) return candidate;
  }
  throw new Error("set POCKETJS_ROOT to a PocketJS source checkout (with platforms/esp-idf) to compile firmware from source");
}

function resolveIdfEnv(): Record<string, string> {
  const idfPath = process.env.IDF_PATH?.trim() || (process.env.HOME ? join(process.env.HOME, "esp/esp-idf") : "");
  if (!idfPath || !existsSync(join(idfPath, "tools/idf.py"))) {
    throw new Error("ESP-IDF not found; set IDF_PATH and source export.sh before running `pocket build --generic`");
  }
  return { IDF_PATH: idfPath };
}

export function createEsp32RuntimeBuilder(options: Esp32BuildOptions) {
  const firmwareRel = options.firmwareDir ?? "firmware";
  const partitionName = options.appPartitionName ?? "pocket_app";

  return async function buildEsp32Runtime(context: RuntimeBuildContext): Promise<void> {
    const firmwareDir = resolve(context.configDirectory, firmwareRel);
    const buildDir = resolve(context.outdir, "idf-build");
    const runtimeDir = resolve(context.outdir, "runtime");
    const pocketjsRoot = resolvePocketJsRoot(context.configDirectory);
    const idfEnv = resolveIdfEnv();

    const idfPy = Bun.which("idf.py");
    if (!idfPy) {
      throw new Error("`idf.py` is not on PATH; run `source $IDF_PATH/export.sh` before building firmware from source");
    }

    mkdirSync(buildDir, { recursive: true });
    await context.run(
      [
        idfPy,
        "-B", buildDir,
        `-DPOCKETJS_ROOT=${pocketjsRoot}`,
        `-DPOCKET_PROFILE_EXPORT_DIR=${context.outdir}`,
        "build",
      ],
      { cwd: firmwareDir, env: { ...idfEnv, POCKETJS_ROOT: pocketjsRoot } },
    );

    const flasherPath = join(buildDir, "flasher_args.json");
    if (!existsSync(flasherPath)) {
      throw new Error(`ESP-IDF build did not emit ${flasherPath}`);
    }
    const flasher = JSON.parse(readFileSync(flasherPath, "utf8")) as IdfFlasherArgs;

    rmSync(runtimeDir, { recursive: true, force: true });
    mkdirSync(runtimeDir, { recursive: true });

    const segments: Esp32FlashSegmentSpec[] = [];
    const runtimeFiles: string[] = [];
    const sortedEntries = Object.entries(flasher.flash_files).sort(([a], [b]) => Number(a) - Number(b));
    for (const [offsetHex, relFile] of sortedEntries) {
      const offset = Number(offsetHex);
      const source = join(buildDir, relFile);
      const destName = basename(relFile);
      const dest = join(runtimeDir, destName);
      mkdirSync(dirname(dest), { recursive: true });
      copyFileSync(source, dest);
      segments.push({ offset, file: destName });
      runtimeFiles.push(destName);
    }

    const flashMode = parseFlashFlag(flasher.write_flash_args, "--flash_mode", "--flash-mode");
    const flashFreq = parseFlashFlag(flasher.write_flash_args, "--flash_freq", "--flash-freq");
    const layout: Esp32FlashLayout = {
      schema: "pocket-esp32-flash-layout/1",
      chip: flasher.extra_esptool_args.chip,
      flashSizeBytes: options.flashSizeBytes,
      ...(flashMode ? { flashMode } : {}),
      ...(flashFreq ? { flashFreq } : {}),
      appPartition: {
        name: partitionName,
        offset: options.appPartitionOffset,
        size: options.appPartitionSize,
      },
      segments,
    };
    writeFileSync(join(runtimeDir, FLASH_LAYOUT_FILE), JSON.stringify(layout, null, 2) + "\n");
    runtimeFiles.push(FLASH_LAYOUT_FILE);

    const pocketjsCommit = (() => {
      const head = Bun.spawnSync(["git", "-C", pocketjsRoot, "rev-parse", "HEAD"], { stdout: "pipe" });
      if (!head.success) return "unknown";
      const dirty = Bun.spawnSync(["git", "-C", pocketjsRoot, "status", "--porcelain", "--untracked-files=no"], { stdout: "pipe" });
      return head.stdout.toString().trim() + (dirty.stdout.toString().trim() ? "-dirty" : "");
    })();

    await writeRuntimeManifest(runtimeDir, {
      target: context.profile.id,
      hostAbi: POCKET_BINDING_GENERATION,
      profile: context.profile,
      files: runtimeFiles,
      pocketjs: pocketjsCommit,
      extra: {
        host: {
          chip: layout.chip,
          appPartition: layout.appPartition.name,
          appOffset: `0x${layout.appPartition.offset.toString(16)}`,
        },
      },
    });
  };
}
