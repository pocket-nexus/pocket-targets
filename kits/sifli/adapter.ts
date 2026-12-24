// SiFli / RT-Thread SDK Composable Board Target adapter.
//
// Turns a SiFli board specification (board package + peripheral drivers +
// PocketJS SiFli host main + defaults) into a `ComposableHostTarget` that
// supports:
//   - Managed Prebuild (`pocket build` / `pocket build --deploy`): stages
//     `<outdir>/sifli-project/`, builds `libpocket_sifli_runtime.a` with Cargo,
//     bakes the bundle's images into `<outdir>/<output>.epic` for the EPIC
//     renderer, fetches/reuses QuickJS-NG via PocketJS, runs
//     `scons --board=<board>`, and emits `<outdir>/<output>.bin` + `sftool` deploy.
//   - Bare Native Engineering (`target.syncAutolink(dir)` / `pocket-targets sync`):
//     emits `autolink_scons.py`, merged `proj.conf`, and `pocket_modules_gen.{h,c}`
//     for an external SiFli SCons project to include.
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync } from "node:fs";
import { cpus } from "node:os";
import { dirname, isAbsolute, join, resolve } from "node:path";
import { pathToFileURL } from "node:url";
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
  resolveComposedHostPath,
  resolveModules,
  resolvePocketJsRoot,
  writeAutolinkDirectory,
  writeFileIfChanged,
  type AutolinkOptions,
  type ComposableHostTarget,
  type ModulePakAssetBaker,
  type PocketNativeModule,
} from "../../core/index.ts";
import { deploySifliBuild } from "./flash.ts";

export interface SifliBoardSpec {
  readonly id: string;
  readonly title: string;
  /** SiFli SDK board name passed to `scons --board=<board>`. */
  readonly board: string;
  /** Chip name passed to `sftool -c` (e.g. `"SF32LB57"`). */
  readonly chip: string;
  /** Flash memory kind passed to `sftool -m` (e.g. `"nor"`). */
  readonly memory?: string;
  /** Rust target triple for PocketJS's `programs/sifli/archive` (default `"thumbv8m.main-none-eabihf"`). */
  readonly rustTarget?: string;
  /** Board directory inside `@pocketjs/targets/targets/<id>`. */
  readonly root: string;
  /** Default `pocket.host.json` path relative to `root`. */
  readonly host: string;
  /** Directory containing `<board>/` (with optional sibling `peripherals/SConscript`), relative to `root`. */
  readonly boardSearchPath: string;
  /** Host `main.c` path relative to `root`. */
  readonly hostMain: string;
  /** Default `proj.conf` file(s) relative to `root`. */
  readonly projConf: readonly string[];
  /** Extra lines for `Kconfig.proj` before `source "$POCKETJS_ROOT/platforms/sifli/Kconfig"`. */
  readonly kconfigProj?: string;
  /** Base modules always included for this board (e.g. board power/panel helper). */
  readonly baseModules: readonly PocketNativeModule[];
  readonly defaultBaud?: number;
}

export interface ComposeSifliOptions {
  /** Additional native modules (e.g. Mote 3D renderer, sensors, probe) to compose. */
  readonly modules?: readonly PocketNativeModule[];
  /** Inline `CONFIG_...` lines merged last into `proj.conf`. */
  readonly projConf?: readonly string[];
  /** Override host contract JSON path. */
  readonly host?: string;
  /** Optional linker section ordering file (`-Wl,--section-ordering-file=...`). */
  readonly linkerOrderFile?: string;
  /** Link the bundle's images in EPIC's formats too (default `true`). */
  readonly nativeTextures?: boolean;
}

function sha256(text: string): string {
  return createHash("sha256").update(text).digest("hex");
}

function resolveSifliSdkPath(): string | undefined {
  const candidates = [
    process.env.SIFLI_SDK,
    process.env.SIFLI_SDK_PATH,
    process.env.RTT_ROOT,
    process.env.HOME ? join(process.env.HOME, "Documents/OpenSiFli/SiFli-SDK") : undefined,
    process.env.HOME ? join(process.env.HOME, "Documents/SiFli-SDK") : undefined,
    process.env.HOME ? join(process.env.HOME, "SiFli-SDK") : undefined,
  ];
  for (const candidate of candidates) {
    if (candidate && existsSync(join(candidate, "export.sh"))) {
      return resolve(candidate);
    }
  }
  return undefined;
}

async function resolveQuickJsSource(pocketjsRoot: string): Promise<string> {
  const explicit = process.env.POCKETJS_QUICKJS_SOURCE?.trim();
  if (explicit && existsSync(join(explicit, "quickjs.h"))) {
    return resolve(explicit);
  }
  const qjsModUrl = pathToFileURL(join(pocketjsRoot, "tools/quickjs-bytecode.ts")).href;
  const specModUrl = pathToFileURL(join(pocketjsRoot, "contracts/spec/quickjs-bytecode.ts")).href;
  const [{ ensureQuickJsSource }, { ESP_IDF_QUICKJS_NG_0_14_0 }] = await Promise.all([
    import(qjsModUrl) as Promise<{ ensureQuickJsSource: (abi: unknown) => { directory: string } }>,
    import(specModUrl) as Promise<{ ESP_IDF_QUICKJS_NG_0_14_0: unknown }>,
  ]);
  const dir = ensureQuickJsSource(ESP_IDF_QUICKJS_NG_0_14_0).directory;
  if (!existsSync(join(dir, "quickjs.h"))) {
    throw new Error(`QuickJS-NG source missing quickjs.h at ${dir}`);
  }
  return dir;
}

/**
 * Write the bundle's images as a native texture table (`.epic`), in formats
 * EPIC reads. The bundle keeps its portable copies for the software fallback.
 * `raw` stores no EZIP streams.
 */
async function bakeNativeTextures(pocketjsRoot: string, bundle: string, out: string, raw: boolean): Promise<void> {
  const toolUrl = pathToFileURL(join(pocketjsRoot, "tools/build/sifli/epic.ts")).href;
  const { bakeEpicTable, bundlePak } = (await import(toolUrl)) as {
    bakeEpicTable: (pak: Uint8Array, options: { raw: boolean }) => { bytes: Uint8Array; images: number };
    bundlePak: (bundle: Uint8Array) => Uint8Array;
  };
  const table = bakeEpicTable(bundlePak(readFileSync(bundle)), { raw });
  writeFileIfChanged(out, table.bytes);
  console.log(`[sifli] ${table.images} image(s), ${table.bytes.length} bytes of native textures -> ${out}`);
}

function mergeProjConf(boardFiles: readonly string[], moduleMerged: string): string {
  const order: string[] = [];
  const byKey = new Map<string, string>();
  const keyOf = (line: string): string => {
    const eq = line.indexOf("=");
    if (line.startsWith("CONFIG_") && eq > 0) return line.slice(0, eq);
    const m = /^#\s*(CONFIG_[A-Za-z0-9_]+)\s+is not set$/.exec(line);
    if (m) return m[1]!;
    return line;
  };
  const ingest = (text: string) => {
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.trim();
      if (!line) continue;
      if (
        line.startsWith("CONFIG_") ||
        (line.startsWith("# CONFIG_") && line.endsWith("is not set"))
      ) {
        const key = keyOf(line);
        if (!byKey.has(key)) order.push(key);
        byKey.set(key, line);
      }
    }
  };
  for (const file of boardFiles) ingest(readFileSync(file, "utf8"));
  ingest(moduleMerged);
  return [
    "# Generated by @pocketjs/targets; do not edit.",
    ...order.map((k) => byKey.get(k)!),
    "",
  ].join("\n");
}

export interface StagedSifliProject {
  readonly projectDir: string;
  readonly buildDir: string;
  readonly projConfChanged: boolean;
}

/** Stage a complete SiFli SCons project inside `<outdir>/sifli-project/`. */
export function stageSifliProject(params: {
  readonly spec: SifliBoardSpec;
  readonly modules: readonly PocketNativeModule[];
  readonly extraProjConf: readonly string[];
  readonly linkerOrderFile?: string;
  readonly outdir: string;
}): StagedSifliProject {
  const projectDir = resolve(params.outdir, "sifli-project");
  const srcDir = join(projectDir, "src");
  const buildDir = join(projectDir, `build_${params.spec.board}_hcpu`);
  mkdirSync(srcDir, { recursive: true });

  const resolvedModules = resolveModules(params.modules);
  const autolink = generateAutolinkArtifacts(resolvedModules, "sifli", {
    extraKconfig: params.extraProjConf,
  });

  // 1. Write autolink_scons.py + pocket_modules_gen.{h,c}
  writeFileIfChanged(join(projectDir, "autolink_scons.py"), autolink.get("autolink_scons.py")!);
  writeFileIfChanged(join(srcDir, "pocket_modules_gen.h"), autolink.get("pocket_modules_gen.h")!);
  writeFileIfChanged(join(srcDir, "pocket_modules_gen.c"), autolink.get("pocket_modules_gen.c")!);

  // 2. Copy host main.c and any sibling headers from host/
  const hostMainPath = resolve(params.spec.root, params.spec.hostMain);
  writeFileIfChanged(join(srcDir, "main.c"), readFileSync(hostMainPath, "utf8"));
  const hostDir = dirname(hostMainPath);
  for (const entry of new Bun.Glob("*.h").scanSync({ cwd: hostDir })) {
    writeFileIfChanged(join(srcDir, entry), readFileSync(join(hostDir, entry), "utf8"));
  }

  // 3. Merge proj.conf
  const boardProjConfFiles = params.spec.projConf.map((f) => resolve(params.spec.root, f));
  const fullProjConf = mergeProjConf(boardProjConfFiles, autolink.get("proj.conf") ?? "");
  writeFileIfChanged(join(projectDir, "proj.conf"), fullProjConf);

  // 4. Write Kconfig, Kconfig.proj, rtconfig.py, SConstruct, SConscript
  writeFileIfChanged(
    join(projectDir, "Kconfig"),
    'source "$SIFLI_SDK/Kconfig.v2"\nrsource "Kconfig.proj"\n',
  );

  const extraKconfigSources: string[] = [];
  for (const mod of resolvedModules) {
    for (const kc of mod.sifli?.kconfig ?? []) {
      const abs = isAbsolute(kc) ? kc : resolve(mod.root, kc);
      extraKconfigSources.push(`source "${abs.replace(/\\/g, "/")}"`);
    }
  }
  const kconfigProj = [
    "# Generated by @pocketjs/targets; do not edit.",
    params.spec.kconfigProj?.trim() ?? "",
    'source "$POCKETJS_ROOT/platforms/sifli/Kconfig"',
    ...extraKconfigSources,
    "",
  ]
    .filter((line, idx, arr) => line !== "" || (idx > 0 && arr[idx - 1] !== ""))
    .join("\n");
  writeFileIfChanged(join(projectDir, "Kconfig.proj"), kconfigProj);

  writeFileIfChanged(
    join(projectDir, "rtconfig.py"),
    "# The board package supplies the HCPU toolchain configuration.\n",
  );

  const sconstruct = `# Generated by @pocketjs/targets; do not edit.
import os
import rtconfig

SIFLI_SDK = os.getenv('SIFLI_SDK')
if not SIFLI_SDK:
    print('Source the SiFli SDK export script first.')
    exit(1)
from building import *

PrepareEnv()
AddBootLoader(SIFLI_SDK, rtconfig.CHIP)
SifliEnv()

TARGET = rtconfig.OUTPUT_DIR + rtconfig.TARGET_NAME + '.' + rtconfig.TARGET_EXT
objs = PrepareBuilding(None)
env = GetCurrentEnv()
DoBuilding(TARGET, objs)
AddFTAB(SIFLI_SDK, rtconfig.CHIP)
GenDownloadScript(env)
`;
  writeFileIfChanged(join(projectDir, "SConstruct"), sconstruct);

  const extraOrderLine = params.linkerOrderFile
    ? `env.AppendUnique(LINKFLAGS=['-Wl,--section-ordering-file=' + ${JSON.stringify(params.linkerOrderFile.replace(/\\/g, "/"))}])\n`
    : "";

  const sconscript = `# Generated by @pocketjs/targets; do not edit.
import os
from building import *

Import('SIFLI_SDK')
env = GetCurrentEnv()
cwd = GetCurrentDir()
root = os.environ['POCKETJS_ROOT']
quickjs = os.environ['POCKETJS_QUICKJS_SOURCE']
out = os.path.join(Dir('.').abspath, 'app')
platform = os.path.join(root, 'platforms', 'sifli')
src_dir = os.path.join(cwd, 'src')

objs = SConscript(os.path.join(SIFLI_SDK, 'SConscript'), variant_dir='sifli_sdk', duplicate=0)
${extraOrderLine}env.AppendUnique(CCFLAGS=['-isystem', quickjs, '-Wno-unknown-pragmas'])
env.AppendUnique(CPPPATH=[src_dir])

flags = env['CCFLAGS'] + ['-O2', '-D_GNU_SOURCE', '-DQUICKJS_NG_BUILD', '-D__DJGPP',
                          '-fno-strict-aliasing', '-w', '-Wno-incompatible-pointer-types']
for unit in ('quickjs', 'dtoa', 'libregexp', 'libunicode'):
    objs += env.Object(os.path.join(out, 'qjs_' + unit + '.o'),
                       os.path.join(quickjs, unit + '.c'), CCFLAGS=flags)

objs += SConscript(os.path.join(platform, 'SConscript'), variant_dir='pocketjs', duplicate=0)
Import('PocketjsEmbed')
objs += env.Object(PocketjsEmbed('app', os.environ['POCKET_BUNDLE']))
objs += env.Object(PocketjsEmbed('epic', os.environ['POCKET_NATIVE_TEXTURES']))

exec(open(os.path.join(cwd, 'autolink_scons.py')).read(), globals())
POCKET_MODULES_DIR = src_dir
POCKET_MODULES_C = os.path.join(src_dir, 'pocket_modules_gen.c')
pocket_autolink(env, objs, obj_dir=out)

objs += env.Object(os.path.join(out, 'main.o'), os.path.join(src_dir, 'main.c'))
Return('objs')
`;
  writeFileIfChanged(join(projectDir, "SConscript"), sconscript);

  // 5. Track proj.conf hash so Kconfig changes force a clean .config regeneration
  const hashFile = join(projectDir, ".proj.conf.sha256");
  const nextHash = sha256(fullProjConf);
  const prevHash = existsSync(hashFile) ? readFileSync(hashFile, "utf8").trim() : undefined;
  const projConfChanged = prevHash !== nextHash;
  if (projConfChanged) {
    rmSync(join(buildDir, ".config"), { force: true });
    rmSync(join(buildDir, "rtconfig.h"), { force: true });
    writeFileIfChanged(hashFile, nextHash + "\n");
  }

  return { projectDir, buildDir, projConfChanged };
}

function buildSifliTargetInternal(
  spec: SifliBoardSpec,
  state: {
    readonly modules: readonly PocketNativeModule[];
    readonly projConf: readonly string[];
    readonly host: string;
    readonly linkerOrderFile?: string;
    readonly nativeTextures: boolean;
  },
): ComposableHostTarget<ComposeSifliOptions> {
  const resolvedModules = resolveModules([...spec.baseModules, ...state.modules]);
  const extraCapabilities = collectCapabilities(resolvedModules);
  const moduleEnv = collectModuleEnv(resolvedModules, "sifli");
  const effectiveHost = resolveComposedHostPath(
    isAbsolute(state.host) ? state.host : resolve(spec.root, state.host),
    extraCapabilities,
  );
  const rustTarget = spec.rustTarget ?? "thumbv8m.main-none-eabihf";
  const boardSearchPath = resolve(spec.root, spec.boardSearchPath);

  const build: RuntimeBuild = {
    hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
    steps: { kind: "compilerOnly" },
    input: "bundle",
    artifact: "{outdir}/{output}.bin",
    async run(context: RuntimeBuildContext) {
      if (!context.application) {
        throw new Error(`SiFli target "${spec.id}" requires a compiled JS bundle`);
      }
      const pocketjsRoot = await resolvePocketJsRoot({
        platform: "sifli",
        projectDir: context.configDirectory,
      });
      const quickjsDir = await resolveQuickJsSource(pocketjsRoot);

      // 1. Build libpocket_sifli_runtime.a from PocketJS Rust sources
      const cargoDir = resolve(context.outdir, "cargo");
      const archivePath = join(cargoDir, rustTarget, "release", "libpocket_sifli_runtime.a");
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
          join(pocketjsRoot, "programs/sifli/archive/Cargo.toml"),
        ],
        {
          cwd: pocketjsRoot,
          env: {
            CARGO_TARGET_DIR: cargoDir,
            CARGO_PROFILE_RELEASE_PANIC: "abort",
          },
        },
      );

      // 2. Stage the SCons project and bake native textures
      const staged = stageSifliProject({
        spec,
        modules: resolvedModules,
        extraProjConf: state.projConf,
        linkerOrderFile: state.linkerOrderFile,
        outdir: context.outdir,
      });
      const texturesPath = join(context.outdir, `${context.output}.epic`);
      if (state.nativeTextures) {
        const conf = readFileSync(join(staged.projectDir, "proj.conf"), "utf8");
        // The executor registers no EZIP stream without the decoder or beside VG Lite.
        // Kconfig reads the first character of a bool's value, so `=n # why` is off too.
        const off = (option: string) => new RegExp(`^(?:# CONFIG_${option} is not set$|CONFIG_${option}=n)`, "m").test(conf);
        const raw = off("POCKETJS_EPIC_EZIP") || (/^CONFIG_USING_VGLITE=y/m.test(conf) && !off("POCKETJS_EPIC_VGLITE"));
        await bakeNativeTextures(pocketjsRoot, context.application.bundlePath, texturesPath, raw);
      } else {
        writeFileIfChanged(texturesPath, ""); // the renderer reads no table from zero bytes
      }

      const jobs = Math.max(1, Math.min(cpus().length || 4, 8));
      const sconsArgs = [`--board=${spec.board}`, `-j${jobs}`];
      const sconsEnv: Record<string, string> = {
        ...moduleEnv,
        POCKETJS_ROOT: pocketjsRoot,
        POCKET_PROFILE_EXPORT_DIR: context.outdir,
        POCKET_BUNDLE: context.application.bundlePath,
        POCKET_NATIVE_TEXTURES: texturesPath,
        POCKET_RUNTIME_ARCHIVE: archivePath,
        POCKETJS_QUICKJS_SOURCE: quickjsDir,
        SIFLI_SDK_BOARD_SEARCH_PATH: boardSearchPath,
        PYTHONDONTWRITEBYTECODE: "1",
      };

      // 3. Run SCons (directly if SIFLI_SDK + scons are active, otherwise source export.sh)
      if (Bun.which("scons") && process.env.SIFLI_SDK) {
        await context.run(["scons", ...sconsArgs], {
          cwd: staged.projectDir,
          env: sconsEnv,
        });
      } else {
        const sdkPath = resolveSifliSdkPath();
        if (!sdkPath) {
          throw new Error(
            "SiFli SDK not found; set SIFLI_SDK or source $SIFLI_SDK/export.sh before running `pocket build`",
          );
        }
        await context.run(
          [
            "bash",
            "-c",
            'saved=("$@"); set --; . "$POCKET_SIFLI_SDK/export.sh" >/dev/null; exec scons "${saved[@]}"',
            "--",
            ...sconsArgs,
          ],
          {
            cwd: staged.projectDir,
            env: { ...sconsEnv, POCKET_SIFLI_SDK: sdkPath },
          },
        );
      }

      // 4. Copy main.bin to <outdir>/<output>.bin (and keep ftab.bin + sftool_param.json in buildDir)
      const builtBin = join(staged.buildDir, "main.bin");
      if (!existsSync(builtBin)) {
        throw new Error(`SiFli SCons build did not emit ${builtBin}`);
      }
      copyFileSync(builtBin, join(context.outdir, `${context.output}.bin`));
    },
    async deploy(context: RuntimeBuildContext) {
      const sifliBuildDir = resolve(context.outdir, "sifli-project", `build_${spec.board}_hcpu`);
      await deploySifliBuild(context, sifliBuildDir, {
        chip: spec.chip,
        memory: spec.memory ?? "nor",
        baud: spec.defaultBaud ?? 1000000,
      });
    },
  };

  const moduleAssets = collectAssets(resolvedModules);
  const baseTarget: PocketHostTarget & { readonly assets?: readonly ModulePakAssetBaker[] } = {
    kind: "pocket-host-target/1",
    host: effectiveHost,
    title: `${spec.title} (SiFli)`,
    root: spec.root,
    build,
    ...(moduleAssets.length ? { assets: moduleAssets } : {}),
  };

  const compose = (options: ComposeSifliOptions): ComposableHostTarget<ComposeSifliOptions> =>
    buildSifliTargetInternal(spec, {
      modules: [...state.modules, ...(options.modules ?? [])],
      projConf: [...state.projConf, ...(options.projConf ?? [])],
      host: options.host ?? state.host,
      linkerOrderFile: options.linkerOrderFile ?? state.linkerOrderFile,
      nativeTextures: options.nativeTextures ?? state.nativeTextures,
    });

  const syncAutolink = (outDir: string, options?: AutolinkOptions): string[] =>
    writeAutolinkDirectory(resolvedModules, "sifli", outDir, {
      ...options,
      extraKconfig: [...state.projConf, ...(options?.extraKconfig ?? [])],
    });

  // Attach composable metadata as non-enumerable properties so `defineHostConfig()`
  // strict key validation sees only PocketHostTarget keys.
  Object.defineProperties(baseTarget, {
    id: { value: spec.id, enumerable: false },
    platform: { value: "sifli" as const, enumerable: false },
    modules: { value: resolvedModules, enumerable: false },
    compose: { value: compose, enumerable: false },
    extend: { value: compose, enumerable: false },
    syncAutolink: { value: syncAutolink, enumerable: false },
  });

  return baseTarget as ComposableHostTarget<ComposeSifliOptions>;
}

/** Create a composable SiFli / RT-Thread board target. */
export function createSifliBoardTarget(
  spec: SifliBoardSpec,
): ComposableHostTarget<ComposeSifliOptions> {
  return buildSifliTargetInternal(spec, {
    modules: [],
    projConf: [],
    host: spec.host,
    nativeTextures: true,
  });
}
