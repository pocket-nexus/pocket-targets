// Native build for the Nintendo DSi ROM: the ARMv5TE SDK archive from Cargo's build-std, QuickJS
// for the ARM9, and the ROM's make in the devkitARM container (libnds, calico and ndstool come
// from there too).
import { existsSync, mkdirSync } from "node:fs";
import { homedir, availableParallelism } from "node:os";
import { join, resolve } from "node:path";
import type { RuntimeBuildContext } from "@pocketjs/framework/host-config";

/** The devkitARM image the 3DS builds pin: it carries libnds, calico and ndstool. */
export const DSI_CONTAINER_IMAGE =
  "devkitpro/devkitarm@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5";
export const DSI_RUST_TARGET = "armv5te-none-eabi";
/** The nightly that build-std needs for core and alloc on the ARM9 target. */
export const DSI_NIGHTLY = "nightly-2026-07-02";
/** The QuickJS the PocketJS guest binds (Bellard's API, POCKET_QJS_BELLARD). */
export const DSI_QUICKJS_PIN = {
  repository: "https://github.com/pocket-nexus/quickjs-rs.git",
  revision: "ba5bdd0dc013518768e76cd9e05cd30ed53dd35b",
};

const TARGETS_ROOT = resolve(import.meta.dir, "../..");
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
  if (!Bun.which("docker")) {
    throw new Error("PocketJS dsi: docker was not found on PATH. The DSi toolchain (devkitARM, libnds, calico) only exists in a container.");
  }
  const daemon = capture(["docker", "info", "--format", "{{.ServerVersion}}"]);
  if (daemon.exitCode !== 0) {
    throw new Error(`PocketJS dsi: the Docker daemon is not responding — start Docker and retry.\n${daemon.stderr.trim() || daemon.stdout.trim()}`);
  }
  const image = capture(["docker", "image", "inspect", "--format", "{{.Id}}", DSI_CONTAINER_IMAGE]);
  if (image.exitCode !== 0) {
    throw new Error(`PocketJS dsi: the ${DSI_CONTAINER_IMAGE} image is not present locally. Run:\n  docker pull ${DSI_CONTAINER_IMAGE}`);
  }
  return image.stdout.trim();
}

function preflightRust(): { rustup: string; rustc: string } {
  const rustup = Bun.which("rustup") ?? join(homedir(), ".cargo/bin/rustup");
  if (!existsSync(rustup)) throw new Error("PocketJS dsi: rustup not found (expected ~/.cargo/bin/rustup). Install Rust from https://rustup.rs.");
  const rustc = capture([rustup, "run", DSI_NIGHTLY, "rustc", "--version"]);
  if (rustc.exitCode !== 0) throw new Error(`PocketJS dsi: the ${DSI_NIGHTLY} toolchain is not installed. Run:\n  rustup toolchain install ${DSI_NIGHTLY}`);
  const components = capture([rustup, "component", "list", "--toolchain", DSI_NIGHTLY, "--installed"]);
  if (!components.stdout.split(/\r?\n/).some(line => line.startsWith("rust-src"))) {
    throw new Error(`PocketJS dsi: rust-src is required to build core and alloc for ${DSI_RUST_TARGET}. Run:\n  rustup component add rust-src --toolchain ${DSI_NIGHTLY}`);
  }
  const compiler = capture([rustup, "which", "--toolchain", DSI_NIGHTLY, "rustc"]);
  if (compiler.exitCode !== 0) throw new Error("PocketJS dsi: cannot resolve the pinned Rust compiler");
  return { rustup, rustc: compiler.stdout.trim() };
}

/**
 * The QuickJS sources the pin names. POCKETJS_QUICKJS_SOURCE may point at a checkout of the same
 * revision; otherwise the pinned checkout is cloned into the PocketJS source cache once.
 */
export function resolveDsiQuickJsSource(): string {
  const explicit = process.env.POCKETJS_QUICKJS_SOURCE?.trim();
  if (explicit) {
    if (!existsSync(join(explicit, "quickjs.c"))) throw new Error(`PocketJS dsi: POCKETJS_QUICKJS_SOURCE=${explicit} has no quickjs.c`);
    return resolve(explicit);
  }
  const checkout = join(homedir(), ".cache", "pocketjs", "sources", `quickjs-${DSI_QUICKJS_PIN.revision}`);
  if (!existsSync(join(checkout, "libquickjs-sys", "embed", "quickjs", "quickjs.c"))) {
    mkdirSync(join(checkout, ".."), { recursive: true });
    const clone = capture(["git", "clone", "--no-checkout", DSI_QUICKJS_PIN.repository, checkout]);
    const checkedOut = clone.exitCode === 0 && capture(["git", "-C", checkout, "checkout", "--detach", DSI_QUICKJS_PIN.revision]).exitCode === 0;
    if (!checkedOut) throw new Error(`PocketJS dsi: cannot fetch QuickJS ${DSI_QUICKJS_PIN.revision} from ${DSI_QUICKJS_PIN.repository}`);
  }
  return join(checkout, "libquickjs-sys", "embed", "quickjs");
}

/** The ARMv5TE runtime archive: pocket-archive with the software renderer, no_std, built from the PocketJS checkout. */
export async function buildDsiArchive(options: {
  pocketjsRoot: string; outdir: string; context: RuntimeBuildContext;
}): Promise<string> {
  preflightContainer();
  const { rustup, rustc } = preflightRust();
  const cargoDirectory = join(options.outdir, "cargo");
  const archive = join(cargoDirectory, DSI_RUST_TARGET, "release", "libpocket_archive.a");
  const command = [rustup, "run", DSI_NIGHTLY, "cargo", "rustc", "--locked", "--release", "-p", "pocket-archive",
    "--lib", "--crate-type", "staticlib", "--target", DSI_RUST_TARGET, "-Zbuild-std=core,alloc",
    "--no-default-features", "--features", "software-renderer",
    "--config", 'profile.release.package."pocket-archive".opt-level=3'];
  await options.context.run(command, {
    cwd: options.pocketjsRoot,
    env: { RUSTC: rustc, CARGO_TARGET_DIR: cargoDirectory, CARGO_PROFILE_RELEASE_PANIC: "abort" },
  });
  if (!existsSync(archive)) throw new Error(`PocketJS dsi: the archive build did not produce ${archive}`);
  return archive;
}

/** Run the ROM's make in the devkitARM container; the ROM is written to `rom`. */
export async function buildDsiRom(options: {
  pocketjsRoot: string; outdir: string; archive: string; quickjsSource: string;
  hostDirectory: string; profileDirectory: string; rom: string; context: RuntimeBuildContext;
  /** An application's natives (its platform/dsi/ too) and its bindings_gen.c directory. */
  appNative?: string; appGenerated?: string;
  /** The frame-timing overlay on the bottom screen (PROFILE=1). */
  profile?: boolean;
}): Promise<void> {
  const imageId = preflightContainer();
  const mounts = [
    { hostPath: options.pocketjsRoot, containerPath: "/pocketjs" },
    { hostPath: TARGETS_ROOT, containerPath: "/targets" },
    { hostPath: options.outdir, containerPath: "/outdir" },
    { hostPath: options.quickjsSource, containerPath: "/quickjs" },
    { hostPath: options.hostDirectory, containerPath: "/host" },
    { hostPath: options.profileDirectory, containerPath: "/profile" },
    ...(options.appNative ? [{ hostPath: options.appNative, containerPath: "/app-native" }] : []),
    ...(options.appGenerated ? [{ hostPath: options.appGenerated, containerPath: "/app-gen" }] : []),
  ];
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
    ...(options.profile ? ["PROFILE=1"] : []),
    ...(options.appNative ? ["APP_NATIVE=/app-native"] : []),
    ...(options.appGenerated ? ["APP_GEN=/app-gen"] : []),
  ].join(" ");
  const script = `${CONTAINER_PREAMBLE}\n${make}`;
  const args = ["run", "--rm", "--network=none"];
  if (process.getuid && process.getgid) args.push("--user", `${process.getuid()}:${process.getgid()}`);
  for (const mount of mounts) args.push("-v", `${mount.hostPath}:${mount.containerPath}`);
  args.push("-w", "/outdir", imageId, "bash", "-c", script);
  await options.context.run(["docker", ...args]);
  if (!existsSync(options.rom)) throw new Error(`PocketJS dsi: the ROM build did not produce ${options.rom}`);
}
