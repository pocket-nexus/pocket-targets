// Selects the Rust toolchain PocketJS pins for Cargo builds of its crates.
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";

/**
 * `+<channel>` for the channel in PocketJS's `rust-toolchain.toml`, or
 * `undefined` when the file names none or rustup has not installed it.
 */
export function resolveRustToolchainFlag(pocketjsRoot: string): string | undefined {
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
