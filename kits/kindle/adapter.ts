/* SPDX-License-Identifier: MIT */
// Kindle Linux E-Ink Composable Board Target adapter.
//
// Turns a Kindle board specification (BSP + host `main.c` + host contract) into
// a `ComposableHostTarget` that supports:
//   - Managed Prebuild (`pocket build` / `pocket build --deploy`): stages
//     `<outdir>/kindle-project/`, builds no_std `libpocket_archive.a` with Cargo,
//     cross-compiles QuickJS-NG + PocketJS guest + Kindle E-Ink runtime + board
//     BSP + composed native modules with `zig cc` (static ARMv7 musl hard-float),
//     emits `<outdir>/<output>` and `<outdir>/<output>.sh`, and deploys over SSH.
//   - Bare Native Engineering (`target.syncAutolink(dir)` / `pocket-targets-sync`):
//     emits `autolink.cmake` and `pocket_modules_gen.{h,c}` for an external
//     CMake project to include.
import { createHash } from "node:crypto";
import { chmodSync, copyFileSync, existsSync, mkdirSync, readFileSync, statSync } from "node:fs";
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
  defineNativeModule,
  generateAutolinkArtifacts,
  resolveComposedHostPath,
  resolveModulePath,
  resolveModules,
  resolvePocketJsRoot,
  writeAutolinkDirectory,
  writeFileIfChanged,
  type AutolinkOptions,
  type ComposableHostTarget,
  type ModulePakAssetBaker,
  type PocketNativeModule,
} from "../../core/index.ts";
import { deployKindleBuild, renderKindleLauncherScript } from "./flash.ts";

const KINDLE_KIT_ROOT = resolve(import.meta.dir);

/** Built-in Kindle Linux E-Ink runtime host module (`kits/kindle/runtime`). */
export const pocketKindleRuntimeModule: PocketNativeModule = defineNativeModule({
  id: "pocket-kindle-runtime",
  root: KINDLE_KIT_ROOT,
  description: "Kindle Linux E-Ink PocketJS runtime host (display pipeline, QuickJS guest, bridge)",
  kindle: {
    sources: [
      "runtime/src/host_hooks.c",
      "runtime/src/package.c",
      "runtime/src/bridge.c",
      "runtime/src/guest.c",
      "runtime/src/eink_display.c",
    ],
    includeDirs: ["runtime/include"],
  },
});

export interface KindleBoardSpec {
  readonly id: string;
  readonly title: string;
  /** Rust target triple for `pocket-archive` (default `"armv7-unknown-linux-gnueabihf"`). */
  readonly rustTarget?: string;
  /** Zig CC target triple (default `"arm-linux-musleabihf"`). */
  readonly zigTarget?: string;
  /** Zig CC `-mcpu` value (default `"cortex_a53"`). */
  readonly zigCpu?: string;
  /** Board directory inside `@pocketjs/targets/targets/<id>`. */
  readonly root: string;
  /** Default `pocket.host.json` path relative to `root`. */
  readonly host: string;
  /** Host `main.c` path relative to `root`. */
  readonly hostMain: string;
  /** Base modules always included for this board (e.g. board BSP module). */
  readonly baseModules: readonly PocketNativeModule[];
  /** Default SSH host alias for `pocket build --deploy` (default `"kindle"`). */
  readonly defaultHost?: string;
  /** Default base directory on Kindle storage (default `"/mnt/us/pocketjs"`). */
  readonly defaultRemoteBaseDir?: string;
}

export interface ComposeKindleOptions {
  /** Additional native modules (e.g. peripherals, native canvas, sensors) to compose. */
  readonly modules?: readonly PocketNativeModule[];
  /** Extra C compiler flags appended when compiling module/host sources. */
  readonly cflags?: readonly string[];
  /** Extra linker flags appended when linking the Kindle binary. */
  readonly ldflags?: readonly string[];
  /** Extra preprocessor definitions (`-DKEY=VALUE`). */
  readonly defines?: Readonly<Record<string, string>>;
  /** Override host contract JSON path. */
  readonly host?: string;
  /** Override default SSH host alias for `--deploy`. */
  readonly sshHost?: string;
}

export interface StagedKindleProject {
  readonly projectDir: string;
  readonly objDir: string;
  readonly launcherPath: string;
  readonly bundleAsmPath: string;
  readonly sources: readonly string[];
  readonly includeDirs: readonly string[];
  readonly cflags: readonly string[];
  readonly ldflags: readonly string[];
  readonly defines: Readonly<Record<string, string>>;
}

function sha256(text: string): string {
  return createHash("sha256").update(text).digest("hex").slice(0, 12);
}

function posixPath(p: string): string {
  return p.replace(/\\/g, "/");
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
    "unable to resolve QuickJS-NG 0.16.2 sources; set POCKETJS_QUICKJS_SOURCE or ensure Cargo has rquickjs-sys in its registry cache",
  );
}

function resolveRustToolchainFlag(pocketjsRoot: string): string | undefined {
  const tomlPath = join(pocketjsRoot, "rust-toolchain.toml");
  if (!existsSync(tomlPath)) return undefined;
  const text = readFileSync(tomlPath, "utf8");
  const m = /^\s*channel\s*=\s*"([^"]+)"/m.exec(text);
  if (!m?.[1]) return undefined;
  const channel = m[1];
  const check = Bun.spawnSync(["rustup", "which", "--toolchain", channel, "rustc"], {
    stdout: "pipe",
    stderr: "pipe",
  });
  return check.exitCode === 0 ? `+${channel}` : undefined;
}

/** Generate assembly file embedding a `.pkb` bundle via `.incbin`. */
function renderEmbeddedBundleAsm(bundlePath: string): string {
  const abs = posixPath(resolve(bundlePath));
  const escaped = abs.replace(/\\/g, "\\\\").replace(/"/g, '\\"');
  return [
    "/* Generated by @pocketjs/targets; do not edit. */",
    ".section .rodata",
    ".balign 8",
    ".global pocketjs_app_data",
    "pocketjs_app_data:",
    `    .incbin "${escaped}"`,
    "pocketjs_app_data_end:",
    ".balign 4",
    ".global pocketjs_app_size",
    "pocketjs_app_size:",
    "    .word pocketjs_app_data_end - pocketjs_app_data",
    '.section .note.GNU-stack,"",%progbits',
    "",
  ].join("\n");
}

/** Stage a self-contained Kindle Linux C project inside `<outdir>/kindle-project/`. */
export function stageKindleProject(params: {
  readonly spec: KindleBoardSpec;
  readonly modules: readonly PocketNativeModule[];
  readonly extraCflags: readonly string[];
  readonly extraLdflags: readonly string[];
  readonly extraDefines: Readonly<Record<string, string>>;
  readonly outdir: string;
  readonly outputName: string;
  readonly bundlePath?: string;
  readonly pocketjsRoot?: string;
}): StagedKindleProject {
  const projectDir = resolve(params.outdir, "kindle-project");
  const objDir = join(projectDir, "obj");
  mkdirSync(objDir, { recursive: true });

  const resolvedModules = resolveModules(params.modules);
  const autolink = generateAutolinkArtifacts(resolvedModules, "kindle", {
    pocketjsRoot: params.pocketjsRoot,
  });

  writeFileIfChanged(join(projectDir, "autolink.cmake"), autolink.get("autolink.cmake")!);
  writeFileIfChanged(join(projectDir, "pocket_modules_gen.h"), autolink.get("pocket_modules_gen.h")!);
  writeFileIfChanged(join(projectDir, "pocket_modules_gen.c"), autolink.get("pocket_modules_gen.c")!);

  const hostMainPath = resolve(params.spec.root, params.spec.hostMain);
  writeFileIfChanged(join(projectDir, "main.c"), readFileSync(hostMainPath, "utf8"));
  const hostDir = dirname(hostMainPath);
  for (const entry of new Bun.Glob("*.h").scanSync({ cwd: hostDir })) {
    writeFileIfChanged(join(projectDir, entry), readFileSync(join(hostDir, entry), "utf8"));
  }

  const sources: string[] = [];
  const seenSources = new Set<string>();
  const includeDirs: string[] = [projectDir];
  const seenIncludes = new Set<string>([projectDir]);
  const cflags: string[] = [];
  const seenCflags = new Set<string>();
  const ldflags: string[] = [];
  const seenLdflags = new Set<string>();
  const defines: Record<string, string> = {};

  const pushUnique = (list: string[], seen: Set<string>, value: string) => {
    if (!seen.has(value)) {
      seen.add(value);
      list.push(value);
    }
  };

  for (const mod of resolvedModules) {
    const spec = mod.kindle;
    if (!spec) continue;
    for (const src of spec.sources ?? []) {
      pushUnique(sources, seenSources, resolveModulePath(mod, src));
    }
    for (const inc of spec.includeDirs ?? []) {
      pushUnique(includeDirs, seenIncludes, resolveModulePath(mod, inc));
    }
    for (const flag of spec.cflags ?? []) {
      pushUnique(cflags, seenCflags, flag);
    }
    for (const flag of spec.ldflags ?? []) {
      pushUnique(ldflags, seenLdflags, flag);
    }
    Object.assign(defines, spec.defines);
  }
  pushUnique(sources, seenSources, join(projectDir, "pocket_modules_gen.c"));
  pushUnique(sources, seenSources, join(projectDir, "main.c"));
  for (const flag of params.extraCflags) pushUnique(cflags, seenCflags, flag);
  for (const flag of params.extraLdflags) pushUnique(ldflags, seenLdflags, flag);
  Object.assign(defines, params.extraDefines);

  const bundleAsmPath = join(projectDir, "embedded_bundle.S");
  if (params.bundlePath) {
    writeFileIfChanged(bundleAsmPath, renderEmbeddedBundleAsm(params.bundlePath));
  }

  const launcherPath = join(projectDir, `${params.outputName}.sh`);
  writeFileIfChanged(
    launcherPath,
    renderKindleLauncherScript(params.outputName, params.spec.title),
  );
  chmodSync(launcherPath, 0o755);

  return {
    projectDir,
    objDir,
    launcherPath,
    bundleAsmPath,
    sources,
    includeDirs,
    cflags,
    ldflags,
    defines,
  };
}

function needsRecompile(src: string, obj: string, depStamp: string, stampFile: string): boolean {
  if (!existsSync(obj) || !existsSync(stampFile)) return true;
  if (readFileSync(stampFile, "utf8") !== depStamp) return true;
  return statSync(src).mtimeMs > statSync(obj).mtimeMs;
}

function buildKindleTargetInternal(
  spec: KindleBoardSpec,
  state: {
    readonly modules: readonly PocketNativeModule[];
    readonly cflags: readonly string[];
    readonly ldflags: readonly string[];
    readonly defines: Readonly<Record<string, string>>;
    readonly host: string;
    readonly sshHost?: string;
  },
): ComposableHostTarget<ComposeKindleOptions> {
  const resolvedModules = resolveModules([
    pocketKindleRuntimeModule,
    ...spec.baseModules,
    ...state.modules,
  ]);
  const extraCapabilities = collectCapabilities(resolvedModules);
  const moduleEnv = collectModuleEnv(resolvedModules, "kindle");
  const effectiveHost = resolveComposedHostPath(
    isAbsolute(state.host) ? state.host : resolve(spec.root, state.host),
    extraCapabilities,
  );
  const rustTarget = spec.rustTarget ?? "armv7-unknown-linux-gnueabihf";
  const zigTarget = spec.zigTarget ?? "arm-linux-musleabihf";
  const zigCpu = spec.zigCpu ?? "cortex_a53";

  const build: RuntimeBuild = {
    hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
    steps: { kind: "compilerOnly" },
    input: "bundle",
    artifact: "{outdir}/{output}",
    async run(context: RuntimeBuildContext) {
      if (!context.application) {
        throw new Error(`Kindle target "${spec.id}" requires a compiled JS bundle`);
      }
      const zigBin = Bun.which("zig");
      if (!zigBin) {
        throw new Error("Zig compiler (`zig`) not found on PATH; install Zig to cross-compile Kindle targets");
      }

      const pocketjsRoot = await resolvePocketJsRoot({
        platform: "kindle",
        projectDir: context.configDirectory,
      });
      const quickjsDir = resolveQuickJsSource(pocketjsRoot);

      // 1. Build no_std libpocket_archive.a with software rasterizer for ARMv7 hard-float.
      const cargoDir = resolve(context.outdir, "cargo");
      const archivePath = join(cargoDir, rustTarget, "release", "libpocket_archive.a");
      const toolchainFlag = resolveRustToolchainFlag(pocketjsRoot);
      const cargoCmd = [
        "cargo",
        ...(toolchainFlag ? [toolchainFlag] : []),
        "rustc",
        "--lib",
        "--crate-type",
        "staticlib",
        "--locked",
        "--manifest-path",
        join(pocketjsRoot, "Cargo.toml"),
        "-p",
        "pocket-archive",
        "--no-default-features",
        "--features",
        "software-renderer",
        "--release",
        "--target",
        rustTarget,
      ];
      await context.run(cargoCmd, {
        cwd: pocketjsRoot,
        env: {
          ...moduleEnv,
          CARGO_TARGET_DIR: cargoDir,
          CARGO_PROFILE_RELEASE_PANIC: "abort",
        },
      });
      if (!existsSync(archivePath)) {
        throw new Error(`Cargo build did not emit ${archivePath}`);
      }

      // 2. Stage Kindle project, hook dispatcher, embedded bundle assembly, and launcher.
      const staged = stageKindleProject({
        spec,
        modules: resolvedModules,
        extraCflags: state.cflags,
        extraLdflags: state.ldflags,
        extraDefines: state.defines,
        outdir: context.outdir,
        outputName: context.output,
        bundlePath: context.application.bundlePath,
        pocketjsRoot,
      });

      const commonIncludes = [
        ...staged.includeDirs,
        context.outdir,
        join(pocketjsRoot, "contracts/generated"),
        join(pocketjsRoot, "engine/guest-quickjs/include"),
        join(pocketjsRoot, "engine/guest-quickjs/src"),
        quickjsDir,
      ];
      const includeFlags = commonIncludes.flatMap((dir) => ["-I", dir]);
      const defineFlags = Object.entries(staged.defines).map(([k, v]) => `-D${k}=${v}`);

      const objects: string[] = [];

      // 3a. Compile QuickJS-NG 0.16.2 sources (cached incrementally in objDir).
      const qjsUnits = ["quickjs.c", "dtoa.c", "libregexp.c", "libunicode.c"];
      const qjsBaseFlags = [
        "cc",
        "-target",
        zigTarget,
        `-mcpu=${zigCpu}`,
        "-O2",
        "-ffunction-sections",
        "-fdata-sections",
        "-D_GNU_SOURCE",
        "-DQUICKJS_NG_BUILD",
        "-fno-strict-aliasing",
        "-w",
        "-I",
        quickjsDir,
      ];
      for (const unit of qjsUnits) {
        const src = join(quickjsDir, unit);
        const obj = join(staged.objDir, `qjs_${unit}.o`);
        const stamp = join(staged.objDir, `qjs_${unit}.stamp`);
        const key = `${zigTarget}:${zigCpu}:${src}`;
        if (needsRecompile(src, obj, key, stamp)) {
          await context.run([zigBin, ...qjsBaseFlags, "-c", src, "-o", obj], { env: moduleEnv });
          writeFileIfChanged(stamp, key);
        }
        objects.push(obj);
      }

      // 3b. Compile PocketJS engine/guest-quickjs/src/guest.c.
      {
        const src = join(pocketjsRoot, "engine/guest-quickjs/src/guest.c");
        const obj = join(staged.objDir, "pocket_guest_quickjs.o");
        const stamp = join(staged.objDir, "pocket_guest_quickjs.stamp");
        const key = `${zigTarget}:${zigCpu}:${src}:${quickjsDir}`;
        if (needsRecompile(src, obj, key, stamp)) {
          await context.run(
            [
              zigBin,
              "cc",
              "-target",
              zigTarget,
              `-mcpu=${zigCpu}`,
              "-O2",
              "-ffunction-sections",
              "-fdata-sections",
              "-D_GNU_SOURCE",
              "-w",
              ...includeFlags,
              "-c",
              src,
              "-o",
              obj,
            ],
            { env: moduleEnv },
          );
          writeFileIfChanged(stamp, key);
        }
        objects.push(obj);
      }

      // 3c. Compile all project, runtime, BSP, and composed module C sources strictly (-Wall -Wextra -Werror).
      const strictFlags = [
        "cc",
        "-target",
        zigTarget,
        `-mcpu=${zigCpu}`,
        "-std=c11",
        "-O2",
        "-ffunction-sections",
        "-fdata-sections",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-D_POSIX_C_SOURCE=200809L",
        "-D_GNU_SOURCE",
        ...includeFlags,
        ...defineFlags,
        ...staged.cflags,
      ];
      for (const src of staged.sources) {
        const tag = sha256(src);
        const obj = join(staged.objDir, `src_${tag}.o`);
        await context.run([zigBin, ...strictFlags, "-c", src, "-o", obj], { env: moduleEnv });
        objects.push(obj);
      }

      // 3d. Assemble embedded `.pkb` bundle.
      const bundleObj = join(staged.objDir, "embedded_bundle.o");
      await context.run(
        [
          zigBin,
          "cc",
          "-target",
          zigTarget,
          `-mcpu=${zigCpu}`,
          "-c",
          staged.bundleAsmPath,
          "-o",
          bundleObj,
        ],
        { env: moduleEnv },
      );
      objects.push(bundleObj);

      // 4. Link final static ARMv7 ELF binary.
      const outBinary = join(context.outdir, context.output);
      await context.run(
        [
          zigBin,
          "cc",
          "-target",
          zigTarget,
          `-mcpu=${zigCpu}`,
          "-static",
          "-Wl,--gc-sections",
          "-s",
          ...objects,
          archivePath,
          ...staged.ldflags,
          "-lm",
          "-lpthread",
          "-o",
          outBinary,
        ],
        { env: moduleEnv },
      );
      chmodSync(outBinary, 0o755);

      const outLauncher = join(context.outdir, `${context.output}.sh`);
      copyFileSync(staged.launcherPath, outLauncher);
      chmodSync(outLauncher, 0o755);
    },
    async deploy(context: RuntimeBuildContext) {
      const binaryPath = join(context.outdir, context.output);
      const launcherPath = join(context.outdir, `${context.output}.sh`);
      await deployKindleBuild(context, binaryPath, launcherPath, {
        host: state.sshHost ?? spec.defaultHost ?? "kindle",
        remoteBaseDir: spec.defaultRemoteBaseDir ?? "/mnt/us/pocketjs",
        title: context.app?.title ?? context.output,
      });
    },
  };

  const moduleAssets = collectAssets(resolvedModules);
  const baseTarget: PocketHostTarget & { readonly assets?: readonly ModulePakAssetBaker[] } = {
    kind: "pocket-host-target/1",
    host: effectiveHost,
    title: `${spec.title} (Kindle Linux)`,
    root: spec.root,
    build,
    ...(moduleAssets.length ? { assets: moduleAssets } : {}),
  };

  const compose = (options: ComposeKindleOptions): ComposableHostTarget<ComposeKindleOptions> =>
    buildKindleTargetInternal(spec, {
      modules: [...state.modules, ...(options.modules ?? [])],
      cflags: [...state.cflags, ...(options.cflags ?? [])],
      ldflags: [...state.ldflags, ...(options.ldflags ?? [])],
      defines: { ...state.defines, ...options.defines },
      host: options.host ?? state.host,
      sshHost: options.sshHost ?? state.sshHost,
    });

  const syncAutolink = (outDir: string, options?: AutolinkOptions): string[] =>
    writeAutolinkDirectory(resolvedModules, "kindle", outDir, options);

  Object.defineProperties(baseTarget, {
    id: { value: spec.id, enumerable: false },
    platform: { value: "kindle" as const, enumerable: false },
    modules: { value: resolvedModules, enumerable: false },
    compose: { value: compose, enumerable: false },
    extend: { value: compose, enumerable: false },
    syncAutolink: { value: syncAutolink, enumerable: false },
  });

  return baseTarget as ComposableHostTarget<ComposeKindleOptions>;
}

/** Create a composable Kindle Linux E-Ink board target. */
export function createKindleBoardTarget(
  spec: KindleBoardSpec,
): ComposableHostTarget<ComposeKindleOptions> {
  return buildKindleTargetInternal(spec, {
    modules: [],
    cflags: [],
    ldflags: [],
    defines: {},
    host: spec.host,
  });
}
