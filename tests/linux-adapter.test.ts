import { afterEach, beforeEach, describe, expect, spyOn, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import {
  declaredGlSymbols,
  deployLinuxBuild,
  parseLinuxDeployArgs,
  renderLinuxInstallScript,
  renderLinuxPolkitRule,
  renderLinuxService,
  stageLinuxProject,
  writeGlStubs,
} from "../kits/linux/index.ts";
import { m5stackCardputerZeroHdmi } from "../targets/m5stack-cardputer-zero/index.ts";

const KIT = resolve(import.meta.dir, "../kits/linux");
type Manifest = {
  package: { name: string; build?: string };
  lib?: { path?: string };
  bin?: { name: string; path: string }[];
  dependencies: Record<string, { path?: string } | string>;
  target?: Record<string, { dependencies: Record<string, { path?: string }> }>;
};
const readManifest = (directory: string) => Bun.TOML.parse(readFileSync(join(directory, "Cargo.toml"), "utf8")) as Manifest;

let dir: string;
beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), "pocket-targets-linux-"));
});
afterEach(() => {
  rmSync(dir, { recursive: true, force: true });
});

/** A product's program crate and host contract. */
function product(): { root: string; host: string } {
  const root = join(dir, "product/program");
  mkdirSync(join(root, "src"), { recursive: true });
  writeFileSync(join(root, "src/main.rs"), 'unsafe extern "C" { fn eglProductCall(); }\nfn main() {}\n');
  writeFileSync(join(root, "build.rs"), "fn main() {}\n");
  writeFileSync(join(root, "Cargo.lock"), "version = 4\n");
  writeFileSync(join(root, "Cargo.toml"), `[package]
name = "product-shell"
version = "0.1.0"

[dependencies]
pocket-runtime = { path = "../vendor/pocketjs/engine/runtime" }
pocket-linux-panel = { path = ${JSON.stringify(join(KIT, "rust/pocket_linux_panel"))} }
serde_json = "1"
`);
  const host = join(dir, "product/pocket.host.json");
  writeFileSync(host, JSON.stringify({ format: "pocket-host/2", id: "product-zero" }));
  return { root, host };
}

describe("CardputerZero target", () => {
  test("is a PocketHostTarget with the board's host ID", () => {
    expect(isHostTarget(m5stackCardputerZeroHdmi)).toBe(true);
    expect(Object.keys(m5stackCardputerZeroHdmi).sort()).toEqual(["build", "host", "kind", "root", "title"]);
    expect(m5stackCardputerZeroHdmi.id).toBe("m5stack-cardputer-zero-hdmi");
    expect(m5stackCardputerZeroHdmi.platform).toBe("linux");
    expect(JSON.parse(readFileSync(m5stackCardputerZeroHdmi.host, "utf8")).id).toBe(m5stackCardputerZeroHdmi.id);
    const config = defineHostConfig({
      host: m5stackCardputerZeroHdmi,
      app: {
        id: "dev.pocket.zero.test",
        title: "Zero Test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "zero-test",
        framework: "solid",
        viewport: { fixed: { logical: [360, 640], presentation: "native" } },
        features: ["input.touch", "text.glyphs.baked"],
        tickHz: 60,
      },
    });
    expect(config.host).toBe(m5stackCardputerZeroHdmi);
  });

  test("compose() puts a product's program, contract and service in the target", () => {
    const { root, host } = product();
    const composed = m5stackCardputerZeroHdmi.compose({ host, program: { root } }).compose({ service: { user: "kiosk" } });
    expect(isHostTarget(composed)).toBe(true);
    expect(composed.id).toBe("product-zero");
    expect(composed.host).toBe(host);
    // The kit's program runs a bundle; a product's program decides for itself.
    expect(m5stackCardputerZeroHdmi.build.input).toBe("bundle");
    expect(composed.build.input).toBeUndefined();
    expect(m5stackCardputerZeroHdmi.id).toBe("m5stack-cardputer-zero-hdmi");
  });
});

describe("Linux project staging", () => {
  test("stages the kit's program with PocketJS paths and leaves the sources in the package", () => {
    const { projectDir, binary } = stageLinuxProject({ outdir: dir, pocketjsRoot: "/opt/pocketjs" });
    expect(projectDir).toBe(join(dir, "linux-project"));
    expect(binary).toBe("pocket-linux-host");
    const program = readManifest(projectDir);
    expect(program.package.build).toBe(join(KIT, "host/build.rs"));
    expect(program.bin).toEqual([{ name: binary, path: join(KIT, "host/src/main.rs") }]);
    expect(program.dependencies["pocket-runtime"]).toEqual({ path: "/opt/pocketjs/engine/runtime" });
    const panelDir = join(projectDir, "pocket_linux_panel");
    expect(program.dependencies["pocket-linux-panel"]).toEqual({ path: panelDir });
    const panel = readManifest(panelDir);
    expect(panel.lib?.path).toBe(join(KIT, "rust/pocket_linux_panel/src/lib.rs"));
    expect(panel.target!['cfg(target_os = "linux")']!.dependencies["pocket-gles2"]!.path).toBe("/opt/pocketjs/gfx/gles/pocket-gles2");

    const before = statSync(join(projectDir, "Cargo.toml")).mtimeMs;
    stageLinuxProject({ outdir: dir, pocketjsRoot: "/opt/pocketjs" });
    expect(statSync(join(projectDir, "Cargo.toml")).mtimeMs).toBe(before);
  });

  test("stages a product's program with its lock file and its own dependency paths", () => {
    const { root } = product();
    const { projectDir, binary } = stageLinuxProject({ outdir: join(dir, "out"), pocketjsRoot: "/opt/pocketjs", program: { root } });
    expect(binary).toBe("product-shell");
    const program = readManifest(projectDir);
    expect(program.package.build).toBe(join(root, "build.rs"));
    expect(program.bin).toEqual([{ name: binary, path: join(root, "src/main.rs") }]);
    expect(program.dependencies["pocket-runtime"]).toEqual({ path: join(dir, "product/vendor/pocketjs/engine/runtime") });
    expect(program.dependencies["pocket-linux-panel"]).toEqual({ path: join(projectDir, "pocket_linux_panel") });
    expect(readFileSync(join(projectDir, "Cargo.lock"), "utf8")).toBe("version = 4\n");
  });

  test("GL stubs carry the declared symbols and the board's sonames", async () => {
    const { root } = product();
    const symbols = declaredGlSymbols([join(KIT, "rust"), root]);
    expect(symbols).toContain("eglSwapBuffers");
    expect(symbols).toContain("eglProductCall");
    expect(symbols).toContain("gbm_surface_create");
    expect(symbols).toContain("glReadPixels");
    const commands: string[][] = [];
    const run = async (command: readonly string[]) => {
      commands.push([...command]);
      writeFileSync(command[command.indexOf("-o") + 1]!, "stub");
    };
    const stubs = { outdir: join(dir, "gl"), zigTarget: "aarch64-linux-gnu.2.36", sources: [join(KIT, "rust"), root], run };
    await writeGlStubs(stubs);
    expect(commands).toHaveLength(3);
    expect(commands.map((command) => command.find((arg) => arg.startsWith("-Wl,"))).sort()).toEqual([
      "-Wl,-soname,libEGL.so.1",
      "-Wl,-soname,libGLESv2.so.2",
      "-Wl,-soname,libgbm.so.1",
    ]);
    const egl = readFileSync(join(dir, "gl/libEGL.c"), "utf8");
    expect(egl).toContain("void eglProductCall(void) {}");
    expect(egl).not.toContain("glReadPixels");
    expect(readFileSync(join(dir, "gl/libGLESv2.c"), "utf8")).not.toContain("egl");
    // Unchanged symbols compile nothing.
    await writeGlStubs(stubs);
    expect(commands).toHaveLength(3);
  });
});

describe("Linux deployment", () => {
  test("parses its arguments and rejects others", () => {
    expect(parseLinuxDeployArgs(["--host", "root@zero"], {})).toEqual({
      host: "root@zero", sshConfig: undefined, directory: undefined, enable: false, run: true, dryRun: false,
    });
    expect(parseLinuxDeployArgs(["--dir=/srv/ui/app", "--enable", "--no-run", "--dry-run"], { POCKET_LINUX_HOST: "zero", POCKET_LINUX_SSH_CONFIG: "/tmp/ssh" })).toEqual({
      host: "zero", sshConfig: "/tmp/ssh", directory: "/srv/ui/app", enable: true, run: false, dryRun: true,
    });
    expect(() => parseLinuxDeployArgs([], {})).toThrow("requires --host");
    expect(() => parseLinuxDeployArgs(["--host"], {})).toThrow("--host requires");
    expect(() => parseLinuxDeployArgs(["--host", "-oProxyCommand=x"], {})).toThrow("not an SSH destination");
    expect(() => parseLinuxDeployArgs(["--host", "zero", "--port", "x"], {})).toThrow("unknown linux deploy option");
    for (const directory of ["/opt", "relative/dir", "/opt/a b", "/opt/$(x)"]) {
      expect(() => parseLinuxDeployArgs(["--host", "zero", "--dir", directory], {})).toThrow("--dir requires");
    }
  });

  test("the unit stops the display's other owners and restores the memory reserve", () => {
    const service = { user: "pi", groups: ["video", "input"], conflicts: ["lightdm.service"], minFreeKbytes: 6144 };
    const unit = renderLinuxService({ name: "demo", title: "Demo", service });
    expect(unit).toContain("Conflicts=lightdm.service\n");
    expect(unit).toContain("SupplementaryGroups=video input\n");
    expect(unit).toContain("ExecStart=/opt/pocketjs/demo/demo $POCKET_OPTIONS\n");
    expect(unit).toContain("cp /proc/sys/vm/min_free_kbytes /run/demo.min-free && echo 6144 >");
    expect(unit).toContain("ExecStopPost=");
    expect(renderLinuxService({ name: "demo", title: "Demo", service: { user: "pi", groups: [] } })).not.toContain("min_free_kbytes");
  });

  test("the polkit rule holds for the unit, or for the account's processes without a session", () => {
    const action = "org.freedesktop.NetworkManager.network-control";
    type Subject = { user: string; session: string | null; system_unit: string | null };
    let rule: (action: { id: string }, subject: Subject) => unknown = () => "no rule";
    const polkit = { Result: { YES: "yes" }, addRule: (added: typeof rule) => void (rule = added) };
    new Function("polkit", renderLinuxPolkitRule("demo", { user: "pi", polkit: [action] }))(polkit);
    const decide = (subject: Partial<Subject>, id = action) => rule({ id }, { user: "pi", session: null, system_unit: null, ...subject });
    expect(decide({ system_unit: "demo.service" })).toBe("yes");
    expect(decide({ system_unit: "other.service" })).toBeUndefined();
    expect(decide({})).toBe("yes");
    expect(decide({ session: "c1" })).toBeUndefined();
    expect(decide({ user: "www-data" })).toBeUndefined();
    expect(decide({ system_unit: "demo.service" }, "org.freedesktop.login1.reboot")).toBeUndefined();
    expect(() => renderLinuxPolkitRule("demo", { user: "pi", polkit: ['x"]; evil()'] })).toThrow("not a polkit action");
  });

  test("the install script replaces only a directory pocket build installed", () => {
    // `systemctl` and `chown` are stand-ins; the rest of the script runs.
    const bin = join(dir, "bin");
    const directory = join(dir, "opt/demo");
    const staging = join(dir, "staging");
    mkdirSync(bin);
    for (const tool of ["systemctl", "chown", "sudo"]) {
      writeFileSync(join(bin, tool), tool === "sudo" ? '#!/bin/sh\nshift\nexec "$@"\n' : "#!/bin/sh\n", { mode: 0o755 });
    }
    const install = (rules: string[] = []) => {
      mkdirSync(staging, { recursive: true });
      for (const file of ["demo", "demo.service", ".pocketjs-application", ...rules]) writeFileSync(join(staging, file), "new");
      const script = renderLinuxInstallScript({ name: "demo", staging, directory, enable: false, run: true })
        .replaceAll("/etc/systemd/system", dir)
        .replaceAll("/etc/polkit-1/rules.d", dir);
      return Bun.spawnSync(["sh", "-c", script], { env: { ...process.env, PATH: `${bin}:${process.env.PATH}` } });
    };
    mkdirSync(directory, { recursive: true });
    writeFileSync(join(directory, "precious"), "old");
    const refused = install();
    expect(refused.exitCode).not.toBe(0);
    expect(refused.stderr.toString()).toContain("pocket build did not install it");
    expect(readFileSync(join(directory, "precious"), "utf8")).toBe("old");

    rmSync(directory, { recursive: true });
    for (let round = 0; round < 2; round++) {
      // The second build names no polkit actions, and its rule goes away.
      const installed = install(round === 0 ? ["demo.rules"] : []);
      expect(installed.exitCode, installed.stderr.toString()).toBe(0);
      expect(readFileSync(join(directory, "demo"), "utf8")).toBe("new");
      expect(existsSync(join(dir, "demo.service"))).toBe(true);
      expect(existsSync(join(dir, "50-demo.rules"))).toBe(round === 0);
      expect(existsSync(staging)).toBe(false);
    }
  });

  test("copies the application, then installs it", async () => {
    const application = join(dir, "application");
    mkdirSync(application);
    const commands: string[][] = [];
    const run = async (command: readonly string[]) => void commands.push([...command]);
    const args = ["--host", "root@zero", "--dir", "/srv/ui/demo"];
    await expect(deployLinuxBuild({ args, output: "demo", run }, application)).rejects.toThrow("did not emit");
    writeFileSync(join(application, "demo"), "");
    writeFileSync(join(application, "demo.service"), "");
    const log = spyOn(console, "log").mockImplementation(() => {});
    try {
      await deployLinuxBuild({ args: [...args, "--dry-run"], output: "demo", run }, application);
      expect(commands).toHaveLength(0);
      expect(log).toHaveBeenCalledTimes(3);
      await deployLinuxBuild({ args, output: "demo", run }, application);
    } finally {
      log.mockRestore();
    }
    expect(commands.map((command) => command[0])).toEqual(["ssh", "scp", "ssh"]);
    expect(commands[1]).toEqual(["scp", "-q", "-r", application, "root@zero:/var/tmp/pocketjs-demo"]);
    expect(commands[2]![2]).toContain("ExecStart=/srv/ui/demo/demo ");
    expect(existsSync(join(application, ".pocketjs-application"))).toBe(true);
  });
});
