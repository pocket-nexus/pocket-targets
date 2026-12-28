import { afterEach, beforeEach, describe, expect, spyOn, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { declaredGlSymbols } from "../kits/linux/gl-stubs.ts";
import { PAK_MARKER, renderNextUiInstallScript } from "../kits/nextui/flash.ts";
import { deployNextUiBuild, parseNextUiDeployArgs, stageNextUiProject } from "../kits/nextui/index.ts";
import { trimuiBrick } from "../targets/trimui-brick/index.ts";

const PROGRAM = resolve(import.meta.dir, "../targets/trimui-brick/host");

let dir: string;
beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), "pocket-targets-nextui-"));
});
afterEach(() => {
  rmSync(dir, { recursive: true, force: true });
});

describe("TrimUI Brick target", () => {
  test("is a PocketHostTarget with the board's host ID", () => {
    expect(isHostTarget(trimuiBrick)).toBe(true);
    expect(Object.keys(trimuiBrick).sort()).toEqual(["build", "host", "kind", "root", "title"]);
    expect(trimuiBrick.id).toBe("trimui-brick");
    expect(JSON.parse(readFileSync(trimuiBrick.host, "utf8")).id).toBe(trimuiBrick.id);
    const config = defineHostConfig({
      host: trimuiBrick,
      app: {
        id: "dev.pocket.brick.test",
        title: "Brick Test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "brick-test",
        framework: "solid",
        viewport: { fixed: { logical: [512, 384], presentation: "native" } },
        features: ["input.buttons", "text.glyphs.baked", "audio.pcm"],
        tickHz: 60,
      },
    });
    expect(config.host).toBe(trimuiBrick);
  });

  test("compose() selects the mode and checks the worker's hosts", () => {
    expect(trimuiBrick.build.input).toBe("bundle");
    const aot = trimuiBrick.compose({ mode: "aot" });
    expect(isHostTarget(aot)).toBe(true);
    expect(aot.build.input).toBe("aot");
    expect(trimuiBrick.compose({ allowHosts: ["hacker-news.firebaseio.com"] }).build.input).toBe("bundle");
    for (const host of ["https://a.example", "a.example --cpu", "a.example\nb", "", "-x"]) {
      expect(() => trimuiBrick.compose({ allowHosts: [host] })).toThrow("not a host name");
    }
    expect(() => aot.compose({ allowHosts: ["a.example"] })).toThrow("needs js mode");
  });
});

describe("NextUI project staging", () => {
  test("names the PocketJS crates and leaves the sources in the package", () => {
    const { projectDir, binary } = stageNextUiProject({ outdir: dir, pocketjsRoot: "/opt/pocketjs", program: PROGRAM });
    expect(projectDir).toBe(join(dir, "nextui-project"));
    expect(binary).toBe("pocket-trimui-brick");
    const text = readFileSync(join(projectDir, "Cargo.toml"), "utf8");
    expect(text).not.toContain("third_party");
    const manifest = Bun.TOML.parse(text) as {
      package: { build: string };
      bin: { name: string; path: string }[];
      dependencies: Record<string, { path?: string }>;
    };
    expect(manifest.package.build).toBe(join(PROGRAM, "build.rs"));
    expect(manifest.bin).toEqual([{ name: binary, path: join(PROGRAM, "src/main.rs") }]);
    expect(manifest.dependencies["pocket-runtime"]!.path).toBe("/opt/pocketjs/engine/runtime");
    expect(readFileSync(join(projectDir, "Cargo.lock"), "utf8")).toBe(readFileSync(join(PROGRAM, "Cargo.lock"), "utf8"));

    const before = statSync(join(projectDir, "Cargo.toml")).mtimeMs;
    stageNextUiProject({ outdir: dir, pocketjsRoot: "/opt/pocketjs", program: PROGRAM });
    expect(statSync(join(projectDir, "Cargo.toml")).mtimeMs).toBe(before);
  });

  test("link stubs find the program's SDL2 functions and no Rust helpers", () => {
    const sdl = [{ file: "libSDL2.so", soname: "libSDL2-2.0.so.0", prefix: "SDL_" }];
    const symbols = declaredGlSymbols([PROGRAM], sdl);
    expect(symbols).toContain("SDL_GL_SwapWindow");
    expect(symbols.every((name) => name.startsWith("SDL_"))).toBe(true);
  });
});

describe("NextUI deployment", () => {
  test("parses its arguments and rejects others", () => {
    expect(parseNextUiDeployArgs([])).toEqual({ serial: undefined, dryRun: false });
    expect(parseNextUiDeployArgs(["-s", "abc", "--dry-run"])).toEqual({ serial: "abc", dryRun: true });
    expect(parseNextUiDeployArgs(["--serial=abc"]).serial).toBe("abc");
    expect(() => parseNextUiDeployArgs(["--serial"])).toThrow("--serial requires");
    expect(() => parseNextUiDeployArgs(["--serial", "--dry-run"])).toThrow("--serial requires");
    expect(() => parseNextUiDeployArgs(["--host", "x"])).toThrow("unknown nextui deploy option");
  });

  test("the install script keeps args.txt and refuses a pak it did not install", () => {
    const pak = join(dir, "it's.pak");
    const staging = join(dir, ".staging.pak");
    const install = () => {
      mkdirSync(staging, { recursive: true });
      writeFileSync(join(staging, PAK_MARKER), "");
      writeFileSync(join(staging, "app.pkb"), "new");
      // Without the script's `sync`, which writes out every disk of the computer that runs the test.
      const result = Bun.spawnSync(["sh", "-c", `sync() { :; }\n${renderNextUiInstallScript({ pak, staging })}`]);
      return result.stdout.toString();
    };
    mkdirSync(pak);
    writeFileSync(join(pak, "precious"), "old");
    expect(install()).toContain("refused");
    expect(existsSync(staging)).toBe(false); // a refusal leaves nothing behind
    expect(readFileSync(join(pak, "precious"), "utf8")).toBe("old");

    rmSync(pak, { recursive: true });
    expect(install()).toBe("installed\n");
    writeFileSync(join(pak, "args.txt"), "--cpu");
    writeFileSync(join(pak, "stale"), "");
    expect(install()).toBe("installed\n");
    expect(readFileSync(join(pak, "args.txt"), "utf8")).toBe("--cpu");
    expect(existsSync(join(pak, "stale"))).toBe(false);
    expect(existsSync(staging)).toBe(false);
  });

  test("pushes the pak beside its place, then swaps it in", async () => {
    const commands: string[][] = [];
    let answer = "installed\r\n";
    const run = async (command: readonly string[]) => {
      commands.push([...command]);
      return answer;
    };
    const context = { args: ["--serial", "abc"], outdir: dir, output: "demo" };
    await expect(deployNextUiBuild(context, "tg5040", run)).rejects.toThrow("did not emit");
    const pak = join(dir, "application/demo.pak");
    mkdirSync(pak, { recursive: true });
    writeFileSync(join(pak, PAK_MARKER), "");
    const log = spyOn(console, "log").mockImplementation(() => {});
    try {
      await deployNextUiBuild({ ...context, args: ["--dry-run"] }, "tg5040", run);
      expect(commands).toHaveLength(0);
      await deployNextUiBuild(context, "tg5040", run);
      expect(commands.map((command) => command.slice(0, 4))).toEqual([
        ["adb", "-s", "abc", "shell"],
        ["adb", "-s", "abc", "push"],
        ["adb", "-s", "abc", "shell"],
      ]);
      expect(commands[1]!.slice(4)).toEqual([pak, "/mnt/SDCARD/Tools/tg5040/.demo.pak"]);
      answer = "refused: pocket build did not install it\r\n";
      await expect(deployNextUiBuild(context, "tg5040", run)).rejects.toThrow("refused");
    } finally {
      log.mockRestore();
    }
  });
});
