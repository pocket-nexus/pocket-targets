// ESP-IDF Composable Board Target adapter.
//
// Turns an ESP-IDF board specification (BSP + display/input bring-up + defaults)
// into a `ComposableHostTarget` that supports:
//   - Managed Prebuild (`pocket build` / `pocket build --deploy`): automatically
//     generates `<outdir>/idf-project/` + `<outdir>/aot-workspace/` (when AOT)
//     and runs native `idf.py build` + `esptool merge-bin`.
//   - Bare Native Engineering (`target.syncAutolink(dir)` / `pocket-targets sync`):
//     emits `autolink.cmake`, `sdkconfig.defaults`, `idf_component.yml`, and
//     `pocket_modules_gen.{h,c}` for an external `idf.py` project to include.
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, rmSync } from "node:fs";
import { dirname, isAbsolute, join, resolve } from "node:path";
import type {
  PocketHostTarget,
  RuntimeBuild,
  RuntimeBuildContext,
} from "@pocketjs/framework/host-config";
import {
  collectAssets,
  collectBridgeSchema,
  collectCapabilities,
  collectModuleEnv,
  defineNativeModule,
  generateAutolinkArtifacts,
  resolveComposedHostPath,
  resolveModules,
  writeAutolinkDirectory,
  writeFileIfChanged,
  type AutolinkOptions,
  type ComposableHostTarget,
  type ModuleBridgeSpec,
  type ModulePakAssetBaker,
  type PocketNativeModule,
} from "../../core/index.ts";
import { generateAotWorkspace } from "./aot-gen.ts";
import { deployEspIdfBuild, mergeEspIdfBinary } from "./flash.ts";

const ESP_IDF_KIT_ROOT = resolve(import.meta.dir);

/** Built-in `m5_pocket_app` dual-mode (JS + AOT) application host module. */
export const m5PocketAppModule: PocketNativeModule = defineNativeModule({
  id: "m5-pocket-app",
  root: ESP_IDF_KIT_ROOT,
  description: "Dual-mode (JS / MicroTS AOT) ESP-IDF PocketJS application host and device bridge",
  espIdf: {
    components: ["components/m5_pocket_app"],
    requires: ["m5_pocket_app"],
  },
});

export type EspIdfChip = "esp32p4" | "esp32s3" | "esp32c6" | "esp32c3" | "esp32";

export interface EspIdfBoardSpec {
  readonly id: string;
  readonly title: string;
  readonly chip: EspIdfChip;
  /** Board directory (typically `import.meta.dir`). */
  readonly root: string;
  /** Host contract JSON relative to `root` (default `"pocket.host.json"`). */
  readonly host?: string;
  /** Default execution mode when not overridden in `.compose({ mode })`. */
  readonly defaultMode: "js" | "aot";
  /** Allowed execution modes (default `["js", "aot"]`). */
  readonly supportedModes?: readonly ("js" | "aot")[];
  /** Core board modules (BSP, board host component, etc.) always included. */
  readonly baseModules: readonly PocketNativeModule[];
  /** Default partition table CSV path relative to `root`. */
  readonly partitions: string;
  /** Default board `sdkconfig.defaults` paths relative to `root`. */
  readonly sdkconfigDefaults?: readonly string[];
  /** Board `main.c` template relative to `root` (invokes `pocket_modules_*`). */
  readonly mainEntry: string;
  /** Default AOT image loading strategy (`"preload"`, `"in-place"`, or `"none"`). */
  readonly defaultAotImages?: "none" | "preload" | "in-place";
  /** Default AOT texture budget bytes when `defaultAotImages === "in-place"`. */
  readonly defaultAotTextureBudget?: number;
  /** Default esptool baud rate (default `460800`). */
  readonly defaultBaud?: number;
}

export interface ComposeEspIdfOptions {
  /** Select JS (QuickJS bundle) or AOT (MicroTS Rust) firmware mode. */
  readonly mode?: "js" | "aot";
  /** Additional native modules (board peripherals and/or app-local plugins). */
  readonly modules?: readonly PocketNativeModule[];
  /** Extra Kconfig lines appended after board & module defaults. */
  readonly sdkconfig?: readonly string[];
  /** Custom partition table CSV path (overrides board default). */
  readonly partitions?: string;
  /** Override host contract `pocket.host.json` path. */
  readonly host?: string;
  /** Additional app-level bridge field/event declarations for AOT codegen. */
  readonly bridge?: ModuleBridgeSpec;
  /** AOT build options. */
  readonly aot?: {
    readonly images?: "none" | "preload" | "in-place";
    readonly textureBudget?: number;
    /** Escape hatch: use a hand-written Cargo AOT crate directory instead of auto-generation. */
    readonly customCrate?: string;
    /** Extra Rust statements injected at the top of `DeviceApp::value`. */
    readonly customValueRust?: string;
    /** Extra Rust statements injected at the top of `DeviceApp::event`. */
    readonly customEventRust?: string;
  };
}

function posixPath(p: string): string {
  return p.replace(/\\/g, "/");
}

function cmakeEscape(p: string): string {
  return posixPath(p).replace(/\\/g, "\\\\").replace(/"/g, '\\"');
}

function sha256(text: string): string {
  return createHash("sha256").update(text).digest("hex");
}

function toCIdentifier(raw: string): string {
  const cleaned = raw.toLowerCase().replace(/[^a-z0-9]+/g, "_").replace(/^_+|_+$/g, "");
  return /^[a-z]/.test(cleaned) ? cleaned : `app_${cleaned || "main"}`;
}

/** Locate the PocketJS root directory holding `platforms/esp-idf/pocket_runtime` and `engine/`. */
export function resolvePocketJsRoot(): string {
  const candidates: string[] = [];
  if (process.env.POCKETJS_ROOT?.trim()) candidates.push(resolve(process.env.POCKETJS_ROOT.trim()));
  if (process.env.POCKETJS_FRAMEWORK_ROOT?.trim()) {
    candidates.push(resolve(process.env.POCKETJS_FRAMEWORK_ROOT.trim()));
  }
  try {
    const pkgJson = Bun.resolveSync("@pocketjs/framework/package.json", import.meta.dir);
    candidates.push(dirname(pkgJson));
  } catch {
    // ignore
  }
  try {
    const pkgJson = Bun.resolveSync("@pocketjs/framework/package.json", process.cwd());
    candidates.push(dirname(pkgJson));
  } catch {
    // ignore
  }
  for (const root of candidates) {
    if (existsSync(join(root, "platforms/esp-idf/pocket_runtime"))) {
      return root;
    }
  }
  throw new Error(
    "unable to locate PocketJS (platforms/esp-idf/pocket_runtime); set POCKETJS_ROOT or install @pocketjs/framework",
  );
}

/** Resolve ESP-IDF installation root if `idf.py` is not already on PATH. */
function resolveIdfPath(): string | undefined {
  if (process.env.IDF_PATH?.trim() && existsSync(join(process.env.IDF_PATH.trim(), "export.sh"))) {
    return resolve(process.env.IDF_PATH.trim());
  }
  const home = process.env.HOME;
  if (home) {
    const common = join(home, "esp", "esp-idf");
    if (existsSync(join(common, "export.sh"))) return common;
  }
  return undefined;
}

export interface StagedEspIdfProject {
  readonly projectDir: string;
  readonly buildDir: string;
  readonly aotCrateDir?: string;
  readonly sdkconfigChanged: boolean;
}

export interface StageProjectParams {
  readonly spec: EspIdfBoardSpec;
  readonly mode: "js" | "aot";
  readonly modules: readonly PocketNativeModule[];
  readonly extraSdkconfig: readonly string[];
  readonly partitionsPath: string;
  readonly bridge?: ModuleBridgeSpec;
  readonly aotOptions?: ComposeEspIdfOptions["aot"];
  readonly outdir: string;
  readonly appName: string;
  readonly pocketjsRoot: string;
  readonly profileDir: string;
  readonly bundlePath?: string;
  readonly aotDir?: string;
}

/**
 * Materialize a clean staging ESP-IDF project in `<outdir>/idf-project/` (and
 * `<outdir>/aot-workspace/` in AOT mode). Pure filesystem generation — usable
 * both by `pocket build` and unit tests.
 */
export function stageEspIdfProject(params: StageProjectParams): StagedEspIdfProject {
  const projectDir = resolve(params.outdir, "idf-project");
  const buildDir = resolve(params.outdir, "idf-build");
  const mainDir = join(projectDir, "main");
  mkdirSync(mainDir, { recursive: true });

  const resolvedModules = resolveModules(params.modules);
  const modeLine =
    params.mode === "aot"
      ? "CONFIG_M5_POCKET_APP_MODE_AOT=y"
      : "CONFIG_M5_POCKET_APP_MODE_JS=y";

  // 1. Emit autolink files into projectDir + main/.
  const boardKconfigFiles = (params.spec.sdkconfigDefaults ?? []).map((p) =>
    isAbsolute(p) ? p : resolve(params.spec.root, p),
  );
  const autolink = generateAutolinkArtifacts(resolvedModules, "esp-idf", {
    extraKconfig: [...params.extraSdkconfig, modeLine],
  });

  // Prepend board sdkconfigDefaults before module sdkconfig.defaults so modules
  // and user overrides always win over board defaults.
  const baseBoardLines: string[] = [];
  for (const f of boardKconfigFiles) {
    if (!existsSync(f)) throw new Error(`board sdkconfig.defaults not found: ${f}`);
    baseBoardLines.push(readFileSync(f, "utf8"));
  }
  const mergedSdkconfig = generateAutolinkArtifacts(resolvedModules, "esp-idf", {
    extraKconfig: [...params.extraSdkconfig, modeLine],
  }).get("sdkconfig.defaults")!;

  // Re-merge with board defaults at the bottom of precedence (earliest).
  const fullSdkconfig = mergeBoardAndModuleSdkconfig(
    boardKconfigFiles,
    mergedSdkconfig,
  );

  writeFileIfChanged(join(projectDir, "autolink.cmake"), autolink.get("autolink.cmake")!);
  writeFileIfChanged(join(projectDir, "sdkconfig.defaults"), fullSdkconfig);
  writeFileIfChanged(join(mainDir, "idf_component.yml"), autolink.get("idf_component.yml")!);
  writeFileIfChanged(join(mainDir, "pocket_modules_gen.h"), autolink.get("pocket_modules_gen.h")!);
  writeFileIfChanged(join(mainDir, "pocket_modules_gen.c"), autolink.get("pocket_modules_gen.c")!);

  // 2. Copy partitions.csv and board main.c entry.
  const partContent = readFileSync(params.partitionsPath, "utf8");
  writeFileIfChanged(join(projectDir, "partitions.csv"), partContent);

  const mainEntryPath = isAbsolute(params.spec.mainEntry)
    ? params.spec.mainEntry
    : resolve(params.spec.root, params.spec.mainEntry);
  writeFileIfChanged(join(mainDir, "main.c"), readFileSync(mainEntryPath, "utf8"));

  // 3. Generate AOT workspace if in AOT mode.
  let aotCrateDir: string | undefined;
  if (params.mode === "aot") {
    if (params.aotOptions?.customCrate) {
      aotCrateDir = resolve(params.aotOptions.customCrate);
    } else {
      const bridgeSchema = collectBridgeSchema(resolvedModules, params.bridge);
      aotCrateDir = generateAotWorkspace({
        workspaceDir: resolve(params.outdir, "aot-workspace"),
        pocketjsRoot: params.pocketjsRoot,
        aotDir: params.aotDir ?? resolve(params.outdir, ".application/aot"),
        appName: params.appName,
        bridge: bridgeSchema,
        images: params.aotOptions?.images ?? params.spec.defaultAotImages ?? "preload",
        textureBudget: params.aotOptions?.textureBudget ?? params.spec.defaultAotTextureBudget,
        customValueRust: params.aotOptions?.customValueRust,
        customEventRust: params.aotOptions?.customEventRust,
      });
    }
  }

  // 4. Write top-level CMakeLists.txt and main/CMakeLists.txt.
  const projectCName = toCIdentifier(params.appName);
  const componentsCmake = resolve(ESP_IDF_KIT_ROOT, "components/m5_pocket_app/components.cmake");
  const topCmake = `# Generated by @pocketjs/targets; do not edit.
cmake_minimum_required(VERSION 3.22)
set(POCKETJS_ROOT "${cmakeEscape(params.pocketjsRoot)}" CACHE PATH "PocketJS root directory")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include("${cmakeEscape(componentsCmake)}")
include("\${CMAKE_CURRENT_LIST_DIR}/autolink.cmake")
idf_build_set_property(MINIMAL_BUILD ON)
project(${projectCName})
`;
  writeFileIfChanged(join(projectDir, "CMakeLists.txt"), topCmake);

  const appCallArgs =
    params.mode === "aot"
      ? [
          `    TARGET \${COMPONENT_LIB}`,
          `    NAME ${projectCName}`,
          `    AOT_DIR "${cmakeEscape(params.aotDir ?? resolve(params.outdir, ".application/aot"))}"`,
          `    PROFILE_DIR "${cmakeEscape(params.profileDir)}"`,
          `    AOT_CRATE "${cmakeEscape(aotCrateDir!)}"`,
        ]
      : [
          `    TARGET \${COMPONENT_LIB}`,
          `    NAME ${projectCName}`,
          `    BUNDLE "${cmakeEscape(params.bundlePath ?? resolve(params.outdir, ".application/application.pkb"))}"`,
          `    PROFILE_DIR "${cmakeEscape(params.profileDir)}"`,
        ];

  const mainCmake = `# Generated by @pocketjs/targets; do not edit.
include("\${CMAKE_CURRENT_LIST_DIR}/../autolink.cmake")
idf_component_register(
    SRCS "main.c" "pocket_modules_gen.c"
    INCLUDE_DIRS "."
    REQUIRES \${POCKET_AUTOLINK_REQUIRES}
    EMBED_FILES \${POCKET_AUTOLINK_EMBED_FILES}
)
m5_strict_warnings(\${COMPONENT_LIB})
m5_pocket_app(
${appCallArgs.join("\n")}
)
`;
  writeFileIfChanged(join(mainDir, "CMakeLists.txt"), mainCmake);

  // 5. Track sdkconfig.defaults hash so mode / Kconfig changes trigger a clean reconfigure.
  const hashFile = join(projectDir, ".sdkconfig.defaults.sha256");
  const nextHash = sha256(fullSdkconfig);
  const prevHash = existsSync(hashFile) ? readFileSync(hashFile, "utf8").trim() : undefined;
  const sdkconfigChanged = prevHash !== nextHash;
  if (sdkconfigChanged) {
    rmSync(join(projectDir, "sdkconfig"), { force: true });
    rmSync(buildDir, { recursive: true, force: true });
    writeFileIfChanged(hashFile, nextHash + "\n");
  }

  return { projectDir, buildDir, aotCrateDir, sdkconfigChanged };
}

function mergeBoardAndModuleSdkconfig(
  boardFiles: readonly string[],
  moduleMerged: string,
): string {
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

function buildTargetInternal(
  spec: EspIdfBoardSpec,
  state: {
    readonly mode: "js" | "aot";
    readonly modules: readonly PocketNativeModule[];
    readonly sdkconfig: readonly string[];
    readonly partitions: string;
    readonly host: string;
    readonly bridge?: ModuleBridgeSpec;
    readonly aot?: ComposeEspIdfOptions["aot"];
  },
): ComposableHostTarget<ComposeEspIdfOptions> {
  const supported = spec.supportedModes ?? ["js", "aot"];
  if (!supported.includes(state.mode)) {
    throw new Error(
      `target "${spec.id}" does not support "${state.mode}" mode (supported: ${supported.join(", ")})`,
    );
  }

  const resolvedModules = resolveModules([m5PocketAppModule, ...spec.baseModules, ...state.modules]);
  const extraCapabilities = collectCapabilities(resolvedModules);
  const moduleEnv = collectModuleEnv(resolvedModules, "esp-idf");
  const effectiveHost = resolveComposedHostPath(
    isAbsolute(state.host) ? state.host : resolve(spec.root, state.host),
    extraCapabilities,
  );

  // Resolve partitions path: last module specifying `espIdf.partitions` overrides
  // board default unless user explicitly passed `partitions` in `.compose()`.
  let effectivePartitions = state.partitions;
  if (state.partitions === resolve(spec.root, spec.partitions)) {
    for (const mod of resolvedModules) {
      if (mod.espIdf?.partitions) {
        effectivePartitions = isAbsolute(mod.espIdf.partitions)
          ? mod.espIdf.partitions
          : resolve(mod.root, mod.espIdf.partitions);
      }
    }
  }

  const build: RuntimeBuild = {
    hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
    steps: { kind: "compilerOnly" },
    input: state.mode === "aot" ? "aot" : "bundle",
    artifact: "{outdir}/{output}.bin",
    async run(context: RuntimeBuildContext) {
      const pocketjsRoot = resolvePocketJsRoot();
      const staged = stageEspIdfProject({
        spec,
        mode: state.mode,
        modules: resolvedModules,
        extraSdkconfig: state.sdkconfig,
        partitionsPath: effectivePartitions,
        bridge: state.bridge,
        aotOptions: state.aot,
        outdir: context.outdir,
        appName: context.output,
        pocketjsRoot,
        profileDir: context.outdir,
        bundlePath: context.application?.bundlePath,
        aotDir: context.aot?.directory,
      });

      const sdkconfigFile = join(staged.buildDir, "sdkconfig");
      const hasMatchingTarget =
        existsSync(sdkconfigFile) &&
        readFileSync(sdkconfigFile, "utf8").includes(`CONFIG_IDF_TARGET="${spec.chip}"`);

      const idfArgs = [
        "-C",
        staged.projectDir,
        "-B",
        staged.buildDir,
        `-DSDKCONFIG=${sdkconfigFile}`,
        `-DPOCKETJS_ROOT=${pocketjsRoot}`,
        ...(hasMatchingTarget ? [] : ["set-target", spec.chip]),
        "build",
      ];

      const cargoTargetDir = resolve(context.outdir, "cargo");
      if (Bun.which("idf.py") && process.env.IDF_PATH) {
        await context.run(["idf.py", ...idfArgs], {
          cwd: staged.projectDir,
          env: {
            ...moduleEnv,
            POCKETJS_ROOT: pocketjsRoot,
            CARGO_TARGET_DIR: cargoTargetDir,
            PYTHONDONTWRITEBYTECODE: "1",
          },
        });
      } else {
        const idfPath = resolveIdfPath();
        if (!idfPath) {
          throw new Error(
            "ESP-IDF not found; set IDF_PATH or source $IDF_PATH/export.sh before running `pocket build`",
          );
        }
        await context.run(
          [
            "bash",
            "-c",
            'saved=("$@"); set --; . "$POCKET_IDF_ROOT/export.sh" >/dev/null; exec idf.py "${saved[@]}"',
            "--",
            ...idfArgs,
          ],
          {
            cwd: staged.projectDir,
            env: {
              ...moduleEnv,
              POCKETJS_ROOT: pocketjsRoot,
              POCKET_IDF_ROOT: idfPath,
              CARGO_TARGET_DIR: cargoTargetDir,
              PYTHONDONTWRITEBYTECODE: "1",
            },
          },
        );
      }

      const mergedOut = join(context.outdir, `${context.output}.bin`);
      await mergeEspIdfBinary(context, staged.buildDir, mergedOut);
    },
    async deploy(context: RuntimeBuildContext) {
      const buildDir = resolve(context.outdir, "idf-build");
      const mergedOut = join(context.outdir, `${context.output}.bin`);
      await deployEspIdfBuild(context, buildDir, mergedOut, spec.defaultBaud ?? 460800);
    },
  };

  const moduleAssets = collectAssets(resolvedModules);
  const baseTarget: PocketHostTarget & { readonly assets?: readonly ModulePakAssetBaker[] } = {
    kind: "pocket-host-target/1",
    host: effectiveHost,
    title: `${spec.title} (${state.mode.toUpperCase()})`,
    root: spec.root,
    build,
    ...(moduleAssets.length ? { assets: moduleAssets } : {}),
  };

  const compose = (options: ComposeEspIdfOptions): ComposableHostTarget<ComposeEspIdfOptions> => {
    const mergedBridge: ModuleBridgeSpec | undefined =
      state.bridge || options.bridge
        ? {
            fields: [
              ...(Array.isArray(state.bridge?.fields)
                ? state.bridge.fields
                : Object.keys(state.bridge?.fields ?? {})),
              ...(Array.isArray(options.bridge?.fields)
                ? options.bridge.fields
                : Object.keys(options.bridge?.fields ?? {})),
            ],
            events: [...(state.bridge?.events ?? []), ...(options.bridge?.events ?? [])],
          }
        : undefined;

    return buildTargetInternal(spec, {
      mode: options.mode ?? state.mode,
      modules: [...state.modules, ...(options.modules ?? [])],
      sdkconfig: [...state.sdkconfig, ...(options.sdkconfig ?? [])],
      partitions: options.partitions ? resolve(options.partitions) : state.partitions,
      host: options.host ?? state.host,
      bridge: mergedBridge,
      aot: options.aot ? { ...state.aot, ...options.aot } : state.aot,
    });
  };

  const syncAutolink = (outDir: string, options: AutolinkOptions = {}): string[] => {
    const boardKconfigFiles = (spec.sdkconfigDefaults ?? []).map((p) =>
      isAbsolute(p) ? p : resolve(spec.root, p),
    );
    const modeLine =
      state.mode === "aot"
        ? "CONFIG_M5_POCKET_APP_MODE_AOT=y"
        : "CONFIG_M5_POCKET_APP_MODE_JS=y";
    const written = writeAutolinkDirectory(resolvedModules, "esp-idf", outDir, {
      ...options,
      extraKconfig: [...state.sdkconfig, ...(options.extraKconfig ?? []), modeLine],
    });
    // Re-write sdkconfig.defaults with board defaults layered underneath module overrides.
    const sdkconfigOut = join(resolve(outDir), "sdkconfig.defaults");
    const moduleMerged = readFileSync(sdkconfigOut, "utf8");
    writeFileIfChanged(
      sdkconfigOut,
      mergeBoardAndModuleSdkconfig(boardKconfigFiles, moduleMerged),
    );
    return written;
  };

  // Attach composable metadata & methods as non-enumerable properties so
  // `Object.keys(target)` remains strictly within `PocketHostTarget`'s schema
  // when validated by `defineHostConfig()`.
  const composable = { ...baseTarget };
  Object.defineProperties(composable, {
    id: { value: spec.id, enumerable: false },
    platform: { value: "esp-idf" as const, enumerable: false },
    modules: { value: resolvedModules, enumerable: false },
    compose: { value: compose, enumerable: false },
    extend: { value: compose, enumerable: false },
    syncAutolink: { value: syncAutolink, enumerable: false },
  });
  return Object.freeze(composable) as ComposableHostTarget<ComposeEspIdfOptions>;
}

/** Create a composable ESP-IDF board target implementing `PocketHostTarget`. */
export function createEspIdfBoardTarget(
  spec: EspIdfBoardSpec,
): ComposableHostTarget<ComposeEspIdfOptions> {
  return buildTargetInternal(spec, {
    mode: spec.defaultMode,
    modules: [],
    sdkconfig: [],
    partitions: isAbsolute(spec.partitions) ? spec.partitions : resolve(spec.root, spec.partitions),
    host: spec.host ?? "pocket.host.json",
  });
}
