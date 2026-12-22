import { describe, expect, test } from "bun:test";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "../core/index.ts";
import {
  parseKindleDeployArgs,
  pocketKindleRuntimeModule,
  renderKindleLauncherScript,
  renderKindleLibraryScriptlet,
  stageKindleProject,
} from "../kits/kindle/index.ts";
import {
  kindleKpw5,
  kindleKpw5Bsp,
  kindleKpw5Host,
  kindleKpw5Peripherals,
} from "../targets/kindle-kpw5/index.ts";

describe("Kindle Linux E-Ink composable board target", () => {
  test("kindleKpw5 implements PocketHostTarget and ComposableHostTarget", () => {
    expect(isHostTarget(kindleKpw5)).toBe(true);
    expect(kindleKpw5.id).toBe("kindle-kpw5");
    expect(kindleKpw5.platform).toBe("kindle");
    expect(Object.keys(kindleKpw5).sort()).toEqual([
      "build",
      "host",
      "kind",
      "root",
      "title",
    ]);

    const cfg = defineHostConfig({
      host: kindleKpw5,
      app: {
        id: "dev.pocket.kindle.test",
        title: "Kindle Test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "kindle-test",
        framework: "solid",
        viewport: { fixed: { logical: [618, 824], presentation: "native" } },
        features: ["input.touch", "input.buttons", "text.glyphs.baked"],
        tickHz: 20,
      },
    });
    expect(cfg.host).toBe(kindleKpw5);
  });

  test("composing peripherals and custom modules stages Kindle project and autolink CMake", () => {
    const tmp = mkdtempSync(join(tmpdir(), "pocket-targets-kindle-"));
    try {
      const bakeAssets = () => [{ key: "kindle:demo", data: new Uint8Array([1, 2, 3]) }];
      const customMod = defineNativeModule({
        id: "kindle-canvas",
        root: tmp,
        depends: [kindleKpw5Host],
        capabilities: ["eink.canvas"],
        assets: [bakeAssets],
        hooks: {
          headers: ["kindle_canvas.h"],
          init: "kindle_canvas_init",
          onAppStart: "kindle_canvas_start",
          beforeFrame: "kindle_canvas_before_frame",
          beforePresent: "kindle_canvas_before_present",
          afterFrame: "kindle_canvas_after_frame",
          onRequest: "kindle_canvas_request",
        },
        kindle: {
          sources: ["kindle_canvas.c"],
          includeDirs: ["include"],
          cflags: ["-O3"],
          defines: { KINDLE_CANVAS_SIZE: "512" },
        },
      });

      const composed = kindleKpw5.compose({
        modules: [kindleKpw5Peripherals, customMod],
        defines: { POCKET_DEMO: "1" },
      });

      expect(composed.host).not.toBe(kindleKpw5.host);
      expect((composed as { assets?: readonly unknown[] }).assets).toEqual([bakeAssets]);
      const derivedHost = JSON.parse(readFileSync(composed.host, "utf8")) as {
        id: string;
        capabilities: string[];
      };
      expect(derivedHost.id).toBe("kindle-kpw5");
      expect(derivedHost.capabilities).toContain("eink.canvas");
      expect(derivedHost.capabilities).toContain("input.touch");

      const fakeBundle = join(tmp, "app.pkb");
      const staged = stageKindleProject({
        spec: {
          id: "kindle-kpw5",
          title: "Amazon Kindle Paperwhite 5",
          root: kindleKpw5.root!,
          host: "pocket.host.json",
          hostMain: "host/main.c",
          baseModules: [kindleKpw5Host],
        },
        modules: [pocketKindleRuntimeModule, kindleKpw5Host, kindleKpw5Peripherals, customMod],
        extraCflags: ["-fno-omit-frame-pointer"],
        extraLdflags: [],
        extraDefines: { POCKET_DEMO: "1" },
        outdir: join(tmp, "out"),
        outputName: "ink-studio",
        bundlePath: fakeBundle,
        pocketjsRoot: "/opt/pocketjs",
      });

      expect(existsSync(join(staged.projectDir, "main.c"))).toBe(true);
      expect(existsSync(join(staged.projectDir, "kindle_kpw5_host.h"))).toBe(true);
      expect(existsSync(join(staged.projectDir, "autolink.cmake"))).toBe(true);
      expect(existsSync(staged.bundleAsmPath)).toBe(true);
      expect(existsSync(staged.launcherPath)).toBe(true);

      const genC = readFileSync(join(staged.projectDir, "pocket_modules_gen.c"), "utf8");
      expect(genC).toContain("kindle_kpw5_peripherals_init();");
      expect(genC).toContain("kindle_canvas_init();");
      expect(genC).toContain("kindle_canvas_start(app);");
      expect(genC).toContain("kindle_canvas_before_present(context, runtime)");
      expect(genC).toContain("kindle_canvas_request(context, request);");

      const autolink = readFileSync(join(staged.projectDir, "autolink.cmake"), "utf8");
      expect(autolink).toContain("kindle_kpw5_bsp.c");
      expect(autolink).toContain("kindle_kpw5_peripherals.c");
      expect(autolink).toContain("kindle_canvas.c");
      expect(autolink).toContain('set(POCKETJS_ROOT "/opt/pocketjs")');

      const asm = readFileSync(staged.bundleAsmPath, "utf8");
      expect(asm).toContain(".incbin");
      expect(asm).toContain("pocketjs_app_data:");
      expect(asm).toContain("pocketjs_app_size:");

      // Bare-mode syncAutolink emits autolink.cmake + dispatcher
      const syncDir = join(tmp, "autolink");
      const written = composed.syncAutolink(syncDir);
      expect(written.length).toBe(3);
      expect(existsSync(join(syncDir, "autolink.cmake"))).toBe(true);

      // BSP module stays independent of PocketJS
      const bspHeader = readFileSync(join(kindleKpw5Bsp.root, "bsp/kindle_kpw5_bsp.h"), "utf8");
      const bspSource = readFileSync(join(kindleKpw5Bsp.root, "bsp/kindle_kpw5_bsp.c"), "utf8");
      expect(bspHeader).not.toMatch(/pocket_/);
      expect(bspSource).not.toMatch(/pocket_/);
    } finally {
      rmSync(tmp, { recursive: true, force: true });
    }
  });

  test("parseKindleDeployArgs, library scriptlet, and launcher script generation", () => {
    const parsed = parseKindleDeployArgs([
      "--host",
      "root@192.168.15.244",
      "--dir",
      "/mnt/us/pocketjs/demo",
      "--no-run",
      "--background",
      "--no-library",
      "--icon",
      "cover.png",
      "--kual",
      "--dry-run",
    ]);
    expect(parsed.host).toBe("root@192.168.15.244");
    expect(parsed.remoteDir).toBe("/mnt/us/pocketjs/demo");
    expect(parsed.run).toBe(false);
    expect(parsed.background).toBe(true);
    expect(parsed.installLibrary).toBe(false);
    expect(parsed.iconPath).toBe("cover.png");
    expect(parsed.installKual).toBe(true);
    expect(parsed.dryRun).toBe(true);
    expect(parseKindleDeployArgs([]).installLibrary).toBe(true);
    expect(() => parseKindleDeployArgs(["--bogus"])).toThrow("unknown kindle deploy option");

    const scriptlet = renderKindleLibraryScriptlet({
      title: "Ink Atelier",
      iconRemotePath: "/mnt/us/pocketjs/ink-atelier/cover.png",
      launcherRemotePath: "/mnt/us/pocketjs/ink-atelier/ink-atelier.sh",
    });
    expect(scriptlet).toContain("# Name: Ink Atelier");
    expect(scriptlet).toContain("# Author: PocketJS");
    expect(scriptlet).toContain("# Icon: /mnt/us/pocketjs/ink-atelier/cover.png");
    expect(scriptlet).toContain("# DontUseFBInk");

    const script = renderKindleLauncherScript("ink-studio", "Ink Studio");
    expect(script).toContain("disableEnablePillow");
    expect(script).toContain("killall -STOP awesome");
    expect(script).toContain("killall -CONT awesome");
    expect(script).toContain("trap cleanup EXIT INT TERM HUP");
  });
});
