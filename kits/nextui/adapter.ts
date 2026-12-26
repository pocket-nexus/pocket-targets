/* SPDX-License-Identifier: MIT */
// Handhelds that run NextUI (https://github.com/LoveRetro/NextUI), as Tools
// paks: a directory with `launch.sh`, the board's program and the application.
//
//   <outdir>/nextui-project/   staged Cargo project and link stubs
//   <outdir>/application/      <output>.pak, what `--deploy` copies
//
// The program is the board's own crate, `targets/<board>/host/`.
import { chmodSync, copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import type { PocketHostTarget, RuntimeBuild, RuntimeBuildContext } from "@pocketjs/framework/host-config";
import { resolvePocketJsRoot, writeFileIfChanged } from "../../core/index.ts";
import { resolveRustToolchainFlag } from "../../core/rust-toolchain.ts";
import { wrapCargoManifest } from "../linux/adapter.ts";
import { writeGlStubs, type StubLibrary } from "../linux/gl-stubs.ts";
import { deployNextUiBuild, PAK_MARKER } from "./flash.ts";

/** What a board's program links: SDL2 for the window and its GL context, GLES 2, ALSA. */
const LIBRARIES: readonly StubLibrary[] = [
  { file: "libSDL2.so", soname: "libSDL2-2.0.so.0", prefix: "SDL_" },
  { file: "libGLESv2.so", soname: "libGLESv2.so.2", prefix: "gl[A-Z]" },
  { file: "libasound.so", soname: "libasound.so.2", prefix: "snd_" },
];

export interface NextUiBoardSpec {
  /** The `id` of the host contract. */
  readonly id: string;
  readonly title: string;
  /** Target directory, `targets/<name>`. */
  readonly root: string;
  /** `pocket.host.json` path relative to `root`. */
  readonly host: string;
  /** Directory of the program's Cargo.toml and launch.sh, relative to `root`. */
  readonly program: string;
  /** Rust target triple. */
  readonly rustTarget: string;
  /** The board's glibc version; cargo-zigbuild links against it. */
  readonly glibc: string;
  /** NextUI's platform name, the directory below `Tools/`. */
  readonly platform: string;
}

export interface ComposeNextUiOptions {
  /** `js` (default) runs a bundle in QuickJS, `aot` links the MicroTS output. */
  readonly mode?: "js" | "aot";
  /** Hosts the package's worker may fetch over HTTPS. Default: none. */
  readonly allowHosts?: readonly string[];
}

export interface NextUiHostTarget extends PocketHostTarget {
  readonly id: string;
  readonly platform: "nextui";
  readonly build: RuntimeBuild;
  /** A new target with these options over the current ones. */
  compose(options: ComposeNextUiOptions): NextUiHostTarget;
}

export interface StagedNextUiProject {
  /** Directory of the program's staged Cargo.toml. */
  readonly projectDir: string;
  /** Name of the program's package and binary. */
  readonly binary: string;
}

/**
 * Stage the program's Cargo project in `<outdir>/nextui-project/`. The crate's
 * own `Cargo.lock` is the starting lock file: Cargo keeps its third-party
 * versions and updates the entries of the PocketJS crates when `pocketjsRoot`
 * holds another PocketJS version.
 */
export function stageNextUiProject(params: {
  readonly outdir: string;
  readonly pocketjsRoot: string;
  /** Directory of the program's Cargo.toml. */
  readonly program: string;
}): StagedNextUiProject {
  const crate = resolve(params.program);
  const projectDir = resolve(params.outdir, "nextui-project");
  const manifest = wrapCargoManifest({ crate, pocketjsRoot: params.pocketjsRoot, panelDir: projectDir });
  writeFileIfChanged(join(projectDir, "Cargo.toml"), manifest);
  const lock = join(crate, "Cargo.lock");
  if (existsSync(lock)) writeFileIfChanged(join(projectDir, "Cargo.lock"), readFileSync(lock));
  return { projectDir, binary: (Bun.TOML.parse(manifest) as { package: { name: string } }).package.name };
}

/** Create a NextUI board target from its host contract and program. */
export function createNextUiTarget(spec: NextUiBoardSpec, composed: ComposeNextUiOptions = {}): NextUiHostTarget {
  const mode = composed.mode ?? "js";
  const allowHosts = composed.allowHosts ?? [];
  for (const host of allowHosts) {
    // launch.sh splits hosts.txt at white space.
    if (!/^[A-Za-z0-9](?:[A-Za-z0-9.-]*[A-Za-z0-9])?$/.test(host)) throw new Error(`allowHosts: ${JSON.stringify(host)} is not a host name`);
  }
  if (mode === "aot" && allowHosts.length) throw new Error("allowHosts needs js mode: an AOT application has no worker");
  const program = resolve(spec.root, spec.program);
  const build: RuntimeBuild = {
    hosts: ["darwin-arm64", "darwin-x64", "linux-arm64", "linux-x64"],
    steps: { kind: "compilerOnly" },
    input: mode === "aot" ? "aot" : "bundle",
    artifact: "{outdir}/application",
    async run(context: RuntimeBuildContext) {
      const input = mode === "aot" ? context.aot?.directory : context.application?.bundlePath;
      if (!input) throw new Error(`the NextUI target in ${mode} mode requires ${mode === "aot" ? "MicroTS output" : "a compiled JS bundle"}`);
      if (!Bun.which("cargo-zigbuild") || !Bun.which("zig")) {
        throw new Error(`NextUI builds need cargo-zigbuild and zig on PATH, and the ${spec.rustTarget} Rust target`);
      }
      const pocketjsRoot = await resolvePocketJsRoot({ platform: "linux", projectDir: context.configDirectory });
      const { projectDir, binary } = stageNextUiProject({ outdir: context.outdir, pocketjsRoot, program });
      const stubs = await writeGlStubs({
        outdir: join(projectDir, "stubs"),
        zigTarget: `${spec.rustTarget.split("-")[0]}-linux-gnu.${spec.glibc}`,
        sources: [join(pocketjsRoot, "gfx/gles"), join(pocketjsRoot, "platforms/linux/alsa"), program],
        run: (command) => context.run(command),
        libraries: LIBRARIES,
      });
      // One directory per mode: the two builds differ in features.
      const cargoDir = resolve(context.outdir, mode === "aot" ? "cargo-aot" : "cargo");
      const toolchain = resolveRustToolchainFlag(pocketjsRoot);
      await context.run(
        [
          "cargo",
          ...(toolchain ? [toolchain] : []),
          "zigbuild",
          "--manifest-path",
          join(projectDir, "Cargo.toml"),
          "--release",
          "--target",
          `${spec.rustTarget}.${spec.glibc}`,
          ...(mode === "aot" ? ["--features", "aot"] : []),
        ],
        {
          cwd: pocketjsRoot,
          env: { CARGO_TARGET_DIR: cargoDir, POCKET_NEXTUI_LIBS: stubs, ...(mode === "aot" ? { POCKET_NEXTUI_AOT: resolve(input) } : {}) },
        },
      );
      const pak = resolve(context.outdir, "application", `${context.output}.pak`);
      rmSync(pak, { recursive: true, force: true });
      mkdirSync(pak, { recursive: true });
      copyFileSync(join(cargoDir, spec.rustTarget, "release", binary), join(pak, binary));
      copyFileSync(join(program, "launch.sh"), join(pak, "launch.sh"));
      for (const file of [binary, "launch.sh"]) chmodSync(join(pak, file), 0o755);
      if (mode === "js") copyFileSync(input, join(pak, "app.pkb"));
      if (allowHosts.length) writeFileSync(join(pak, "hosts.txt"), `${allowHosts.join("\n")}\n`);
      writeFileSync(join(pak, PAK_MARKER), `${spec.id}\n`);
    },
    async deploy(context: RuntimeBuildContext) {
      await deployNextUiBuild(context, spec.platform);
    },
  };
  const target: PocketHostTarget = {
    kind: "pocket-host-target/1",
    host: resolve(spec.root, spec.host),
    title: spec.title,
    root: spec.root,
    build,
  };
  // `defineHostConfig()` rejects unknown keys, so these are not enumerable.
  return Object.defineProperties(target, {
    id: { value: spec.id },
    platform: { value: "nextui" },
    compose: { value: (options: ComposeNextUiOptions) => createNextUiTarget(spec, { ...composed, ...options }) },
  }) as NextUiHostTarget;
}
