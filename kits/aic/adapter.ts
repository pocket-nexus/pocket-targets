// ArtInChip Luban-Lite (RT-Thread) Composable Board Target adapter.
//
// Turns an ArtInChip board specification (board BSP + defconfig + PocketJS
// host `main.c`) into a `ComposableHostTarget` that supports:
//   - Managed Prebuild (`pocket build` / `pocket build --deploy`): stages
//     `<outdir>/aic-app/`, builds `libpocket_aic_runtime.a` with Cargo,
//     installs the staged application and merged defconfig into Luban-Lite,
//     runs `scons`, copies the packaged `.img` to `<outdir>/<output>.img`,
//     and flashes over USB with `upgcmd`.
//   - Bare Native Engineering (`target.syncAutolink(dir)` / `pocket-targets-sync`):
//     emits `autolink_scons.py`, merged `defconfig`, and `pocket_modules_gen.{h,c}`
//     for an external Luban-Lite application `SConscript` to include.
import { createHash } from "node:crypto";
import { copyFileSync, cpSync, existsSync, mkdirSync, readFileSync, rmSync } from "node:fs";
import { cpus } from "node:os";
import { dirname, isAbsolute, join, resolve } from "node:path";
import type {
  PocketHostTarget,
  RuntimeBuild,
  RuntimeBuildContext,
} from "@pocketjs/framework/host-config";
import {
  collectAssets,
  collectCapabilities,
  collectModuleEnv,
  generateAutolinkArtifacts,
  mergeKconfigLines,
  resolveComposedHostPath,
  resolveModules,
  writeAutolinkDirectory,
  writeFileIfChanged,
  type AutolinkOptions,
  type ComposableHostTarget,
  type ModulePakAssetBaker,
  type PocketNativeModule,
} from "../../core/index.ts";
import { deployAicBuild } from "./flash.ts";

export interface AicBoardSpec {
  readonly id: string;
  readonly title: string;
  /** Luban-Lite chip family (e.g. `"d12p"`). */
  readonly chip: string;
  /** Luban-Lite board profile name (e.g. `"demo132-nor"`). */
  readonly board: string;
  /** Luban-Lite kernel name (default `"rt-thread"`). */
  readonly kernel?: string;
  /** Luban-Lite application directory name under `application/<kernel>/` (default `"pocketjs"`). */
  readonly app?: string;
  /** Output image filename under `output/<defconfig>/images/` (default `"<chip>_<board>_v1.0.0.img"`). */
  readonly imageName?: string;
  /** Rust target triple for PocketJS's `programs/aic/archive` (default `"riscv32imafc-unknown-none-elf"`). */
  readonly rustTarget?: string;
  /** Board directory inside `@pocketjs/targets/targets/<id>`. */
  readonly root: string;
  /** Default `pocket.host.json` path relative to `root`. */
  readonly host: string;
  /** Host `main.c` path relative to `root`. */
  readonly hostMain: string;
  /** Default `defconfig` file(s) relative to `root`. */
  readonly defconfig: readonly string[];
  /** Extra lines for application `Kconfig` before `$POCKETJS_ROOT/platforms/aic/Kconfig`. */
  readonly kconfigApp?: string;
  /** Base modules always included for this board (e.g. board BSP module). */
  readonly baseModules: readonly PocketNativeModule[];
  /** Default UART0 baud rate for triggering `aicupg` (default `115200`). */
  readonly defaultBaud?: number;
}

export interface ComposeAicOptions {
  /** Additional native modules to compose into the Luban-Lite firmware. */
  readonly modules?: readonly PocketNativeModule[];
  /** Inline `CONFIG_...` / `# CONFIG_... is not set` lines merged last into `defconfig`. */
  readonly defconfig?: readonly string[];
  /** Override host contract JSON path. */
  readonly host?: string;
}

function sha256(text: string): string {
  return createHash("sha256").update(text).digest("hex");
}

function resolvePocketJsRoot(): string {
  const candidates = [
    process.env.POCKETJS_ROOT,
    process.env.POCKETJS_FRAMEWORK_ROOT,
    resolve(process.cwd(), "third_party/pocketjs"),
    resolve(process.cwd(), "node_modules/@pocketjs/framework"),
    resolve(import.meta.dir, "../../node_modules/@pocketjs/framework"),
    resolve(import.meta.dir, "../../../pocketjs"),
  ];
  for (const candidate of candidates) {
    if (candidate && existsSync(join(candidate, "platforms/aic/SConscript"))) {
      return resolve(candidate);
    }
  }
  throw new Error(
    "unable to locate PocketJS AIC platform (`platforms/aic/SConscript`); set POCKETJS_ROOT",
  );
}

export function resolveLubanLiteRoot(): string | undefined {
  const candidates = [
    process.env.LUBAN_LITE_ROOT,
    process.env.AIC_SDK,
    process.env.HOME ? join(process.env.HOME, "luban-lite") : undefined,
    process.env.HOME ? join(process.env.HOME, "aic-d125/luban-lite") : undefined,
  ];
  for (const candidate of candidates) {
    if (candidate && existsSync(join(candidate, "SConstruct"))) {
      return resolve(candidate);
    }
  }
  return undefined;
}

function resolveQuickJsSource(pocketjsRoot: string): string {
  const explicit = process.env.POCKETJS_QUICKJS_SOURCE?.trim();
  if (explicit && existsSync(join(explicit, "quickjs.c"))) {
    return resolve(explicit);
  }
  const resolver = join(pocketjsRoot, "platforms/aic/tools/resolve_quickjs.py");
  if (existsSync(resolver)) {
    const proc = Bun.spawnSync(["python3", resolver, pocketjsRoot], {
      stdout: "pipe",
      stderr: "pipe",
    });
    if (proc.exitCode === 0 && proc.stdout) {
      const dir = new TextDecoder().decode(proc.stdout).trim();
      if (dir && existsSync(join(dir, "quickjs.c"))) {
        return resolve(dir);
      }
    }
  }
  throw new Error(
    "unable to resolve QuickJS-NG 0.16.2 sources; set POCKETJS_QUICKJS_SOURCE or build programs/aic/archive once to populate Cargo cache",
  );
}

export interface StagedAicApp {
  readonly appDir: string;
  readonly defconfigName: string;
  readonly defconfigPath: string;
  readonly defconfigChanged: boolean;
}

/** Stage a self-contained Luban-Lite RT-Thread application inside `<outdir>/aic-app/`. */
export function stageAicApp(params: {
  readonly spec: AicBoardSpec;
  readonly modules: readonly PocketNativeModule[];
  readonly extraDefconfig: readonly string[];
  readonly outdir: string;
}): StagedAicApp {
  const kernel = params.spec.kernel ?? "rt-thread";
  const app = params.spec.app ?? "pocketjs";
  const defconfigName = `${params.spec.chip}_${params.spec.board}_${kernel}_${app}_defconfig`;
  const appDir = resolve(params.outdir, "aic-app");
  mkdirSync(appDir, { recursive: true });

  const resolvedModules = resolveModules(params.modules);
  const autolink = generateAutolinkArtifacts(resolvedModules, "aic", {
    extraKconfig: params.extraDefconfig,
  });

  // 1. Write autolink_scons.py + pocket_modules_gen.{h,c}
  writeFileIfChanged(join(appDir, "autolink_scons.py"), autolink.get("autolink_scons.py")!);
  writeFileIfChanged(join(appDir, "pocket_modules_gen.h"), autolink.get("pocket_modules_gen.h")!);
  writeFileIfChanged(join(appDir, "pocket_modules_gen.c"), autolink.get("pocket_modules_gen.c")!);

  // 2. Copy host main.c and sibling headers from host/
  const hostMainPath = resolve(params.spec.root, params.spec.hostMain);
  writeFileIfChanged(join(appDir, "main.c"), readFileSync(hostMainPath, "utf8"));
  const hostDir = dirname(hostMainPath);
  for (const entry of new Bun.Glob("*.h").scanSync({ cwd: hostDir })) {
    writeFileIfChanged(join(appDir, entry), readFileSync(join(hostDir, entry), "utf8"));
  }

  // 3. Merge board defconfig + module defconfig + compose overrides (last-wins)
  const boardDefconfigFiles = params.spec.defconfig.map((f) => resolve(params.spec.root, f));
  const moduleDefconfigLines = (autolink.get("defconfig") ?? "")
    .split(/\r?\n/)
    .map((l) => l.trim())
    .filter((l) => l.startsWith("CONFIG_") || (l.startsWith("# CONFIG_") && l.endsWith("is not set")));
  const mergedDefconfig = mergeKconfigLines([
    ...boardDefconfigFiles,
    ...moduleDefconfigLines,
    `CONFIG_PRJ_CHIP="${params.spec.chip}"`,
    `CONFIG_PRJ_BOARD="${params.spec.board}"`,
    `CONFIG_PRJ_KERNEL="${kernel}"`,
    `CONFIG_PRJ_APP="${app}"`,
    `CONFIG_PRJ_DEFCONFIG_FILENAME="${defconfigName}"`,
  ]);
  const defconfigPath = join(appDir, defconfigName);
  writeFileIfChanged(defconfigPath, mergedDefconfig);

  // 4. Write Kconfig (board extras + platforms/aic/Kconfig + module Kconfigs)
  const extraKconfigSources: string[] = [];
  for (const mod of resolvedModules) {
    for (const kc of mod.aic?.kconfig ?? []) {
      const abs = isAbsolute(kc) ? kc : resolve(mod.root, kc);
      extraKconfigSources.push(`source "${abs.replace(/\\/g, "/")}"`);
    }
  }
  const kconfig = [
    "# Generated by @pocketjs/targets; do not edit.",
    params.spec.kconfigApp?.trim() ?? "",
    ...extraKconfigSources,
    "",
  ]
    .filter((line, idx, arr) => line !== "" || (idx > 0 && arr[idx - 1] !== ""))
    .join("\n");
  writeFileIfChanged(join(appDir, "Kconfig"), kconfig);

  // 5. Write Luban-Lite application SConscript
  const sconscript = `# Generated by @pocketjs/targets; do not edit.
import os
Import("RTT_ROOT")
Import("rtconfig")
import building
from building import *

cwd = GetCurrentDir()
env = building.Env
pocketjs_root = os.environ["POCKETJS_ROOT"]
bundle_path = os.environ["POCKET_BUNDLE"]
profile_dir = os.environ["POCKET_PROFILE_EXPORT_DIR"]
os.environ["POCKETJS_ENABLE"] = "1"

group = []
group += SConscript(os.path.join(pocketjs_root, "platforms", "aic", "SConscript"),
                    variant_dir="pocketjs", duplicate=0)
Import("PocketjsEmbed")
group += PocketjsEmbed("app", bundle_path)

cpppath = [
    cwd,
    os.path.join(pocketjs_root, "platforms", "aic", "include"),
    os.path.join(pocketjs_root, "contracts", "generated"),
    os.path.join(pocketjs_root, "gfx", "aic", "render-ge2d", "include"),
    os.path.abspath(profile_dir),
]
strict_flags = (
    " -O2 -Wall -Wextra -Werror"
    " -Wno-cast-function-type -Wno-unused-parameter -Wno-sign-compare -Wno-absolute-value"
)

exec(open(os.path.join(cwd, "autolink_scons.py")).read(), globals())
POCKET_MODULES_DIR = cwd
POCKET_MODULES_C = os.path.join(cwd, "pocket_modules_gen.c")
pocket_autolink(env, group, cpppath=cpppath, ccflags=strict_flags)

group += DefineGroup("Applications", [File("main.c")], depend=[""],
                     CPPPATH=cpppath + POCKET_AIC_INCLUDE_DIRS,
                     LOCAL_CCFLAGS=strict_flags)
Return("group")
`;
  writeFileIfChanged(join(appDir, "SConscript"), sconscript);

  const hashFile = join(appDir, ".defconfig.sha256");
  const nextHash = sha256(mergedDefconfig);
  const prevHash = existsSync(hashFile) ? readFileSync(hashFile, "utf8").trim() : undefined;
  const defconfigChanged = prevHash !== nextHash;
  if (defconfigChanged) {
    writeFileIfChanged(hashFile, nextHash + "\n");
  }

  return { appDir, defconfigName, defconfigPath, defconfigChanged };
}

function buildAicTargetInternal(
  spec: AicBoardSpec,
  state: {
    readonly modules: readonly PocketNativeModule[];
    readonly defconfig: readonly string[];
    readonly host: string;
  },
): ComposableHostTarget<ComposeAicOptions> {
  const resolvedModules = resolveModules([...spec.baseModules, ...state.modules]);
  const extraCapabilities = collectCapabilities(resolvedModules);
  const moduleEnv = collectModuleEnv(resolvedModules, "aic");
  const effectiveHost = resolveComposedHostPath(
    isAbsolute(state.host) ? state.host : resolve(spec.root, state.host),
    extraCapabilities,
  );
  const rustTarget = spec.rustTarget ?? "riscv32imafc-unknown-none-elf";
  const kernel = spec.kernel ?? "rt-thread";
  const app = spec.app ?? "pocketjs";
  const imageName = spec.imageName ?? `${spec.chip}_${spec.board}_v1.0.0.img`;

  const build: RuntimeBuild = {
    hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
    steps: { kind: "compilerOnly" },
    input: "bundle",
    artifact: "{outdir}/{output}.img",
    async run(context: RuntimeBuildContext) {
      if (!context.application) {
        throw new Error(`ArtInChip target "${spec.id}" requires a compiled JS bundle`);
      }
      const pocketjsRoot = resolvePocketJsRoot();
      const sdkRoot = resolveLubanLiteRoot();
      if (!sdkRoot) {
        throw new Error(
          "ArtInChip Luban-Lite SDK not found; set LUBAN_LITE_ROOT (or install at ~/luban-lite)",
        );
      }

      // 1. Build libpocket_aic_runtime.a from PocketJS Rust sources
      const cargoDir = resolve(context.outdir, "cargo");
      const archivePath = join(cargoDir, rustTarget, "release", "libpocket_aic_runtime.a");
      await context.run(
        [
          "cargo",
          "build",
          "--release",
          "--locked",
          "--no-default-features",
          "--target",
          rustTarget,
          "--manifest-path",
          join(pocketjsRoot, "programs/aic/archive/Cargo.toml"),
        ],
        {
          cwd: pocketjsRoot,
          env: {
            CARGO_TARGET_DIR: cargoDir,
            CARGO_PROFILE_RELEASE_PANIC: "abort",
          },
        },
      );

      const quickjsDir = resolveQuickJsSource(pocketjsRoot);

      // 2. Stage Luban-Lite application and defconfig
      const staged = stageAicApp({
        spec,
        modules: resolvedModules,
        extraDefconfig: state.defconfig,
        outdir: context.outdir,
      });

      // 3. Sync staged app + defconfig into Luban-Lite workspace
      const sdkAppDir = join(sdkRoot, "application", kernel, app);
      rmSync(sdkAppDir, { recursive: true, force: true });
      cpSync(staged.appDir, sdkAppDir, { recursive: true });
      const sdkDefconfig = join(sdkRoot, "target", "configs", staged.defconfigName);
      copyFileSync(staged.defconfigPath, sdkDefconfig);

      const jobs = Math.max(1, Math.min(cpus().length || 4, 16));
      const sconsEnv: Record<string, string> = {
        ...moduleEnv,
        POCKETJS_ROOT: pocketjsRoot,
        POCKETJS_ENABLE: "1",
        POCKET_PROFILE_EXPORT_DIR: context.outdir,
        POCKET_BUNDLE: context.application.bundlePath,
        POCKET_RUNTIME_ARCHIVE: archivePath,
        POCKETJS_QUICKJS_SOURCE: quickjsDir,
        PYTHONDONTWRITEBYTECODE: "1",
      };

      const dotConfig = join(sdkRoot, ".config");
      const activeCfg = existsSync(dotConfig) ? readFileSync(dotConfig, "utf8") : "";
      const needsDefconfig =
        staged.defconfigChanged ||
        !activeCfg.includes(`CONFIG_PRJ_DEFCONFIG_FILENAME="${staged.defconfigName}"`);

      if (needsDefconfig) {
        await context.run(["scons", `--apply-defconfig=${staged.defconfigName}`], {
          cwd: sdkRoot,
          env: sconsEnv,
        });
      }
      await context.run(["scons", `-j${jobs}`], {
        cwd: sdkRoot,
        env: sconsEnv,
      });

      // 4. Copy built firmware image to <outdir>/<output>.img
      const outDirName = `${spec.chip}_${spec.board}_${kernel}_${app}`;
      const builtImg = join(sdkRoot, "output", outDirName, "images", imageName);
      if (!existsSync(builtImg)) {
        throw new Error(`Luban-Lite SCons build did not emit ${builtImg}`);
      }
      copyFileSync(builtImg, join(context.outdir, `${context.output}.img`));
    },
    async deploy(context: RuntimeBuildContext) {
      const imgPath = join(context.outdir, `${context.output}.img`);
      await deployAicBuild(context, imgPath, {
        sdkRoot: resolveLubanLiteRoot(),
        baud: spec.defaultBaud ?? 115200,
      });
    },
  };

  const moduleAssets = collectAssets(resolvedModules);
  const baseTarget: PocketHostTarget & { readonly assets?: readonly ModulePakAssetBaker[] } = {
    kind: "pocket-host-target/1",
    host: effectiveHost,
    title: `${spec.title} (Luban-Lite)`,
    root: spec.root,
    build,
    ...(moduleAssets.length ? { assets: moduleAssets } : {}),
  };

  const compose = (options: ComposeAicOptions): ComposableHostTarget<ComposeAicOptions> =>
    buildAicTargetInternal(spec, {
      modules: [...state.modules, ...(options.modules ?? [])],
      defconfig: [...state.defconfig, ...(options.defconfig ?? [])],
      host: options.host ?? state.host,
    });

  const syncAutolink = (outDir: string, options?: AutolinkOptions): string[] =>
    writeAutolinkDirectory(resolvedModules, "aic", outDir, {
      ...options,
      extraKconfig: [...state.defconfig, ...(options?.extraKconfig ?? [])],
    });

  Object.defineProperties(baseTarget, {
    id: { value: spec.id, enumerable: false },
    platform: { value: "aic" as const, enumerable: false },
    modules: { value: resolvedModules, enumerable: false },
    compose: { value: compose, enumerable: false },
    extend: { value: compose, enumerable: false },
    syncAutolink: { value: syncAutolink, enumerable: false },
  });

  return baseTarget as ComposableHostTarget<ComposeAicOptions>;
}

/** Create a composable ArtInChip Luban-Lite (RT-Thread) board target. */
export function createAicBoardTarget(
  spec: AicBoardSpec,
): ComposableHostTarget<ComposeAicOptions> {
  return buildAicTargetInternal(spec, {
    modules: [],
    defconfig: [],
    host: spec.host,
  });
}
