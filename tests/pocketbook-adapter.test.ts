import { afterEach, beforeEach, describe, expect, spyOn, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import {
  deployPocketBookBuild,
  detectPocketBookMount,
  parsePocketBookDeployArgs,
  renderPocketBookLauncher,
  stagePocketBookProject,
} from "../kits/pocketbook/index.ts";
import { pocketBook } from "../targets/pocketbook/index.ts";

const HOST_CRATE = resolve(import.meta.dir, "../kits/pocketbook/host");

let dir: string;
beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), "pocket-targets-pocketbook-"));
});
afterEach(() => {
  rmSync(dir, { recursive: true, force: true });
});

describe("PocketBook target", () => {
  test("is a PocketHostTarget that keeps the pocketbook host ID", () => {
    expect(isHostTarget(pocketBook)).toBe(true);
    expect(Object.keys(pocketBook).sort()).toEqual(["build", "host", "kind", "root", "title"]);
    expect(JSON.parse(readFileSync(pocketBook.host, "utf8")).id).toBe("pocketbook");
    const config = defineHostConfig({
      host: pocketBook,
      app: {
        id: "dev.pocket.pocketbook.test",
        title: "PocketBook Test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "pocketbook-test",
        framework: "solid",
        viewport: { fixed: { logical: [480, 272], presentation: "integer-fit" } },
        features: ["input.touch", "input.buttons", "text.glyphs.baked"],
        tickHz: 60,
      },
    });
    expect(config.host).toBe(pocketBook);
  });

  test("stages the host crate against a PocketJS source tree", () => {
    const project = stagePocketBookProject({ outdir: dir, pocketjsRoot: "/opt/pocketjs" });
    expect(project).toBe(join(dir, "pocketbook-project"));
    for (const file of ["Cargo.lock", "build.rs", "src/main.rs", "src/refresh.rs", "src/compat.c"]) {
      expect(readFileSync(join(project, file), "utf8")).toBe(readFileSync(join(HOST_CRATE, file), "utf8"));
    }
    const manifest = Bun.TOML.parse(readFileSync(join(project, "Cargo.toml"), "utf8")) as {
      workspace: object;
      dependencies: Record<string, { path?: string; rev?: string }>;
      "build-dependencies": Record<string, { path?: string }>;
    };
    expect(manifest.workspace).toEqual({});
    expect(manifest.dependencies["pocket-ui-surface"]!.path).toBe("/opt/pocketjs/engine/ui-surface");
    expect(manifest["build-dependencies"]["pocket-profile-build"]!.path).toBe("/opt/pocketjs/engine/profile-build");
    // The lock file pins the revision the manifest asks for.
    expect(readFileSync(join(HOST_CRATE, "Cargo.lock"), "utf8")).toContain(
      `inkview-rs?rev=${manifest.dependencies.inkview!.rev}#`,
    );

    const before = statSync(join(project, "src/main.rs")).mtimeMs;
    stagePocketBookProject({ outdir: dir, pocketjsRoot: "/opt/pocketjs" });
    expect(statSync(join(project, "src/main.rs")).mtimeMs).toBe(before);
  });
});

describe("PocketBook deployment", () => {
  function application(): string {
    const outdir = join(dir, "runtime");
    mkdirSync(join(outdir, "application/demo"), { recursive: true });
    for (const file of ["demo/pocketbook-host", "demo/app.js", "demo/app.pak", "demo.app"]) {
      writeFileSync(join(outdir, "application", file), file);
    }
    return outdir;
  }

  test("parses its arguments and rejects others", () => {
    expect(parsePocketBookDeployArgs([])).toEqual({ mount: undefined, dryRun: false });
    expect(parsePocketBookDeployArgs(["--mount", "/media/pb", "--dry-run"])).toEqual({ mount: "/media/pb", dryRun: true });
    expect(parsePocketBookDeployArgs(["--mount=/media/pb"]).mount).toBe("/media/pb");
    expect(() => parsePocketBookDeployArgs(["--mount"])).toThrow("--mount requires");
    expect(() => parsePocketBookDeployArgs(["--port", "x"])).toThrow("unknown pocketbook deploy option");
  });

  test("detects the volume by its exact applications directory", () => {
    const volumes = join(dir, "volumes");
    // macOS: the system volume has /Applications on a case-insensitive disk.
    mkdirSync(join(volumes, "Macintosh HD/Applications"), { recursive: true });
    expect(detectPocketBookMount([join(dir, "missing"), volumes])).toBeUndefined();
    mkdirSync(join(volumes, "PB629/applications"), { recursive: true });
    expect(detectPocketBookMount([join(dir, "missing"), volumes])).toBe(join(volumes, "PB629"));
  });

  test("copies the application and its launcher", () => {
    const outdir = application();
    const mount = join(dir, "PB629");
    mkdirSync(mount);
    const log = spyOn(console, "log").mockImplementation(() => {});
    try {
      deployPocketBookBuild({ outdir, output: "demo", args: ["--mount", mount, "--dry-run"] });
      expect(log).toHaveBeenCalledTimes(4);
      expect(existsSync(join(mount, "applications"))).toBe(false);
      deployPocketBookBuild({ outdir, output: "demo", args: ["--mount", mount] });
    } finally {
      log.mockRestore();
    }
    for (const file of ["demo/pocketbook-host", "demo/app.js", "demo/app.pak", "demo.app"]) {
      expect(readFileSync(join(mount, "applications", file), "utf8")).toBe(file);
    }
    expect(() =>
      deployPocketBookBuild({ outdir, output: "demo", args: ["--mount", join(dir, "absent")] }),
    ).toThrow("PocketBook storage not found");
  });

  test("the launcher runs the host inside the application directory", () => {
    const script = renderPocketBookLauncher("demo", "pocketbook-host");
    expect(script).toStartWith("#!/bin/sh\n");
    expect(script).toContain('cd "/mnt/ext1/applications/demo" || exit 1');
    expect(script).toContain("exec ./pocketbook-host >pocketjs.log 2>&1");
  });
});
