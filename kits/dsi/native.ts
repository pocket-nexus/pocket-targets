// Native build for the Nintendo DSi ROM: the ARMv5TE SDK archive from Cargo's build-std, QuickJS for
// the ARM9, and the ROM's make in the devkitARM container (libnds, calico and ndstool come from
// there too). The ROM's native modules are composed by the target (adapter.ts).
import { existsSync, mkdirSync, renameSync, rmSync } from "node:fs";
import { availableParallelism } from "node:os";
import { join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";
import { cacheRoot } from "../../core/pocketjs-source.ts";
import { resolveRustToolchainFlag } from "../../core/rust-toolchain.ts";

/** The devkitARM image the 3DS builds pin: it carries libnds, calico and ndstool. */
export const DSI_CONTAINER_IMAGE =
  "devkitpro/devkitarm@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5";
export const DSI_RUST_TARGET = "armv5te-none-eabi";
/** The QuickJS the PocketJS guest binds (Bellard's API, POCKET_QJS_BELLARD). */
export const DSI_QUICKJS_PIN = {
  repository: "https://github.com/pocket-nexus/quickjs-rs.git",
  revision: "ba5bdd0dc013518768e76cd9e05cd30ed53dd35b",
};

const TARGETS_ROOT = resolve(import.meta.dir, "../..");

/**
 * The container engine: `docker` by default. `POCKETJS_CONTAINER=podman` selects Podman, which takes
 * the same arguments for everything this file runs.
 */
export function containerEngine(env: Readonly<Record<string, string | undefined>> = process.env): string {
  return env.POCKETJS_CONTAINER?.trim() || "docker";
}
const CONTAINER_PREAMBLE = [
  "set -euo pipefail",
  'export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"',
  'export DEVKITARM="${DEVKITARM:-/opt/devkitpro/devkitARM}"',
  'export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"',
].join("\n");

function capture(command: string[]): { exitCode: number; stdout: string; stderr: string } {
  const child = Bun.spawnSync(command, { stdout: "pipe", stderr: "pipe" });
  return { exitCode: child.exitCode ?? 1, stdout: child.stdout.toString(), stderr: child.stderr.toString() };
}

function preflightContainer(): string {
  const engine = containerEngine();
  if (!Bun.which(engine)) {
    throw new Error(`PocketJS dsi: ${engine} was not found on PATH. The DSi toolchain (devkitARM, libnds, calico) only exists in a container.`);
  }
  const daemon = capture([engine, "info", "--format", "{{.ServerVersion}}"]);
  if (daemon.exitCode !== 0) {
    throw new Error(`PocketJS dsi: the ${engine} daemon is not responding; start it and retry.\n${daemon.stderr.trim() || daemon.stdout.trim()}`);
  }
  const image = capture([engine, "image", "inspect", "--format", "{{.Id}}", DSI_CONTAINER_IMAGE]);
  if (image.exitCode !== 0) {
    throw new Error(`PocketJS dsi: the ${DSI_CONTAINER_IMAGE} image is not present locally. Run:\n  ${engine} pull ${DSI_CONTAINER_IMAGE}`);
  }
  return image.stdout.trim();
}

/**
 * The `+channel` flag for the Rust toolchain PocketJS pins, or none when it names no channel. The
 * toolchain needs the rust-src component: build-std compiles core and alloc for the ARM9 target.
 */
function preflightRust(pocketjsRoot: string): string[] {
  if (!Bun.which("cargo")) throw new Error("PocketJS dsi: cargo was not found on PATH. Install Rust from https://rustup.rs.");
  const flag = resolveRustToolchainFlag(pocketjsRoot);
  const channel = flag ? flag.slice(1) : undefined;
  const rustup = Bun.which("rustup");
  if (channel && rustup) {
    const components = capture([rustup, "component", "list", "--toolchain", channel, "--installed"]);
    if (!components.stdout.split(/\r?\n/).some(line => line.startsWith("rust-src"))) {
      throw new Error(`PocketJS dsi: rust-src is required to build core and alloc for ${DSI_RUST_TARGET}. Run:\n  rustup component add rust-src --toolchain ${channel}`);
    }
  }
  return flag ? [flag] : [];
}

/**
 * The QuickJS sources the pin names. POCKETJS_QUICKJS_SOURCE may point at a checkout of the same
 * revision; otherwise the pinned checkout is cloned once into the PocketJS cache.
 */
export function resolveDsiQuickJsSource(): string {
  const explicit = process.env.POCKETJS_QUICKJS_SOURCE?.trim();
  if (explicit) {
    if (!existsSync(join(explicit, "quickjs.c"))) throw new Error(`PocketJS dsi: POCKETJS_QUICKJS_SOURCE=${explicit} has no quickjs.c`);
    return resolve(explicit);
  }
  const checkout = join(cacheRoot(), "sources", `quickjs-${DSI_QUICKJS_PIN.revision}`);
  if (!existsSync(join(checkout, "libquickjs-sys", "embed", "quickjs", "quickjs.c"))) {
    // Cloned beside the checkout and renamed into place, so an interrupted clone leaves no partial checkout.
    const staging = `${checkout}.partial-${process.pid}`;
    rmSync(staging, { recursive: true, force: true });
    mkdirSync(join(checkout, ".."), { recursive: true });
    const clone = capture(["git", "clone", "--no-checkout", DSI_QUICKJS_PIN.repository, staging]);
    const checkedOut = clone.exitCode === 0 && capture(["git", "-C", staging, "checkout", "--detach", DSI_QUICKJS_PIN.revision]).exitCode === 0;
    if (!checkedOut) {
      rmSync(staging, { recursive: true, force: true });
      throw new Error(`PocketJS dsi: cannot fetch QuickJS ${DSI_QUICKJS_PIN.revision} from ${DSI_QUICKJS_PIN.repository}`);
    }
    rmSync(checkout, { recursive: true, force: true });
    renameSync(staging, checkout);
  }
  return join(checkout, "libquickjs-sys", "embed", "quickjs");
}

/** The ARMv5TE runtime archive: pocket-archive with the software renderer, no_std, built from the PocketJS checkout. */
export async function buildDsiArchive(options: {
  pocketjsRoot: string; outdir: string; context: RuntimeBuildContext;
}): Promise<string> {
  preflightContainer();
  const toolchain = preflightRust(options.pocketjsRoot);
  const cargoDirectory = join(options.outdir, "cargo");
  const archive = join(cargoDirectory, DSI_RUST_TARGET, "release", "libpocket_archive.a");
  // build-std compiles core and alloc for this target; the nightly feature gate is enabled with RUSTC_BOOTSTRAP.
  const command = ["cargo", ...toolchain, "rustc", "--locked", "--release", "-p", "pocket-archive",
    "--lib", "--crate-type", "staticlib", "--target", DSI_RUST_TARGET, "-Zbuild-std=core,alloc",
    "--no-default-features", "--features", "software-renderer",
    "--config", 'profile.release.package."pocket-archive".opt-level=3'];
  await options.context.run(command, {
    cwd: options.pocketjsRoot,
    env: { CARGO_TARGET_DIR: cargoDirectory, CARGO_PROFILE_RELEASE_PANIC: "abort", RUSTC_BOOTSTRAP: "1" },
  });
  if (!existsSync(archive)) throw new Error(`PocketJS dsi: the archive build did not produce ${archive}`);
  return archive;
}

/** One host directory the container sees at a fixed path. */
interface Mount {
  readonly hostPath: string;
  readonly containerPath: string;
}

/**
 * The ROM's make in the devkitARM container. The ROM is written to `rom`. `modules` are the
 * composed native modules' sources and include directories, as absolute host paths; the directory
 * holding the generated dispatcher is `generatedDirectory`.
 */
export async function buildDsiRom(options: {
  pocketjsRoot: string; outdir: string; archive: string; quickjsSource: string;
  hostDirectory: string; profileDirectory: string; rom: string; context: RuntimeBuildContext;
  generatedDirectory: string;
  moduleSources: readonly string[]; moduleIncludes: readonly string[]; moduleFlags: readonly string[];
  /** The frame-timing overlay on the bottom screen (PROFILE=1). */
  profile?: boolean;
}): Promise<void> {
  const imageId = preflightContainer();
  const fixed: Mount[] = [
    { hostPath: options.pocketjsRoot, containerPath: "/pocketjs" },
    { hostPath: TARGETS_ROOT, containerPath: "/targets" },
    { hostPath: options.outdir, containerPath: "/outdir" },
    { hostPath: options.quickjsSource, containerPath: "/quickjs" },
    { hostPath: options.hostDirectory, containerPath: "/host" },
    { hostPath: options.profileDirectory, containerPath: "/profile" },
    { hostPath: options.generatedDirectory, containerPath: "/modules-gen" },
  ];
  // Sources mount their own directory and include directories mount as themselves. Each directory is
  // mounted once, at a path of its own, so two modules' sources keep their names.
  const spaced = [...options.moduleSources, ...options.moduleIncludes].find(path => /\s/.test(path));
  if (spaced) throw new Error(`PocketJS dsi: module path "${spaced}" contains whitespace; the ROM's make takes module paths as words`);
  const moduleDirectories = [...new Set([
    ...options.moduleSources.map(path => resolve(path, "..")),
    ...options.moduleIncludes.map(path => resolve(path)),
  ])];
  const moduleMounts = moduleDirectories
    .filter(dir => !fixed.some(mount => dir === mount.hostPath || dir.startsWith(`${mount.hostPath}/`)))
    .map((dir, index) => ({ hostPath: dir, containerPath: `/module${index}` }));
  const mounts = [...fixed, ...moduleMounts];
  const inside = (path: string): string => {
    const absolute = resolve(path);
    for (const mount of [...mounts].sort((a, b) => b.hostPath.length - a.hostPath.length)) {
      if (absolute === mount.hostPath) return mount.containerPath;
      if (absolute.startsWith(`${mount.hostPath}/`)) return mount.containerPath + absolute.slice(mount.hostPath.length);
    }
    throw new Error(`PocketJS dsi: ${absolute} is outside every container mount`);
  };
  const romDirectory = resolve(options.rom, "..");
  mkdirSync(romDirectory, { recursive: true });
  const make = [
    `make -C /targets/kits/dsi/rom -j${availableParallelism()}`,
    `POCKETJS_ROOT=/pocketjs`,
    `RUNTIME_LIB=${inside(options.archive)}`,
    `QUICKJS_SOURCE=/quickjs`,
    `PROFILE_DIR=/profile`,
    `HOST_DIR=/host`,
    `BUILD_DIR=/outdir/build`,
    `OUT=${inside(options.rom)}`,
    `MODULE_GEN=/modules-gen`,
    ...(options.profile ? ["PROFILE=1"] : []),
  ].join(" ");
  // The module lists go in the environment, not the command line: a flag's quotes would otherwise need
  // escaping through the shell. Make splits them on spaces, which module paths may not contain.
  const moduleEnvironment = {
    MODULE_SOURCES: ["/modules-gen/pocket_modules_gen.c", ...options.moduleSources.map(inside)].join(" "),
    MODULE_INCLUDES: options.moduleIncludes.map(inside).join(" "),
    MODULE_CFLAGS: options.moduleFlags.join(" "),
  };
  const script = `${CONTAINER_PREAMBLE}\n${make}`;
  const args = ["run", "--rm", "--network=none"];
  if (process.getuid && process.getgid) args.push("--user", `${process.getuid()}:${process.getgid()}`);
  for (const mount of mounts) args.push("-v", `${mount.hostPath}:${mount.containerPath}`);
  for (const [key, value] of Object.entries(moduleEnvironment)) args.push("-e", `${key}=${value}`);
  args.push("-w", "/outdir", imageId, "bash", "-c", script);
  await options.context.run([containerEngine(), ...args]);
  if (!existsSync(options.rom)) throw new Error(`PocketJS dsi: the ROM build did not produce ${options.rom}`);
}
