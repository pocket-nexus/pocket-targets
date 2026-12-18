import { describe, expect, test } from "bun:test";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "../core/index.ts";
import { parseAicFlashArgs, stageAicApp } from "../kits/aic/index.ts";
import { aicD125Demo132, aicD125Demo132Bsp } from "../targets/aic-d125-demo132/index.ts";

describe("ArtInChip Luban-Lite composable board target", () => {
  test("aicD125Demo132 implements PocketHostTarget and ComposableHostTarget", () => {
    expect(isHostTarget(aicD125Demo132)).toBe(true);
    expect(aicD125Demo132.id).toBe("aic-d125-demo132");
    expect(aicD125Demo132.platform).toBe("aic");
    expect(Object.keys(aicD125Demo132).sort()).toEqual([
      "build",
      "host",
      "kind",
      "root",
      "title",
    ]);

    const cfg = defineHostConfig({
      host: aicD125Demo132,
      app: {
        id: "dev.pocket.aic.test",
        title: "D125 Test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "d125-test",
        framework: "solid",
        viewport: { fixed: { logical: [512, 300], presentation: "native" } },
        features: ["input.touch", "text.glyphs.baked"],
        tickHz: 60,
      },
    });
    expect(cfg.host).toBe(aicD125Demo132);
  });

  test("composing a module derives host JSON, merges defconfig last-wins, and stages Luban-Lite app", () => {
    const tmp = mkdtempSync(join(tmpdir(), "pocket-targets-aic-"));
    try {
      const bakeAssets = () => [{ key: "aic:demo", data: new Uint8Array([1, 2, 3]) }];
      const extraMod = defineNativeModule({
        id: "d125-sensor",
        root: tmp,
        capabilities: ["sensor.temp"],
        assets: [bakeAssets],
        hooks: {
          headers: ["d125_sensor.h"],
          init: "d125_sensor_init",
          onGuestReady: "d125_sensor_guest_ready",
          beforeFrame: "d125_sensor_before_frame",
          beforePresent: "d125_sensor_before_present",
          afterFrame: "d125_sensor_after_frame",
        },
        aic: {
          sources: ["d125_sensor.c"],
          includeDirs: ["include"],
          defconfig: ["CONFIG_AIC_GE_CMDQ_BUF_LENGTH=32768", "CONFIG_D125_SENSOR=y"],
        },
      });

      const composed = aicD125Demo132.compose({
        modules: [extraMod],
        defconfig: ["CONFIG_POCKETJS_AIC_HEAP_KB=10240"],
      });

      expect(composed.host).not.toBe(aicD125Demo132.host);
      expect((composed as { assets?: readonly unknown[] }).assets).toEqual([bakeAssets]);
      const derivedHost = JSON.parse(readFileSync(composed.host, "utf8")) as {
        id: string;
        capabilities: string[];
      };
      expect(derivedHost.id).toBe("aic-d125-demo132");
      expect(derivedHost.capabilities).toContain("sensor.temp");
      expect(derivedHost.capabilities).toContain("input.touch");

      const staged = stageAicApp({
        spec: {
          id: "aic-d125-demo132",
          title: "ArtInChip D125CxR-DEMO-V1.0",
          chip: "d12p",
          board: "demo132-nor",
          kernel: "rt-thread",
          app: "pocketjs",
          root: aicD125Demo132.root!,
          host: "pocket.host.json",
          hostMain: "host/main.c",
          defconfig: ["defconfig"],
          baseModules: [aicD125Demo132Bsp],
        },
        modules: [aicD125Demo132Bsp, extraMod],
        extraDefconfig: ["CONFIG_POCKETJS_AIC_HEAP_KB=10240"],
        outdir: join(tmp, "out"),
      });

      expect(staged.defconfigName).toBe("d12p_demo132-nor_rt-thread_pocketjs_defconfig");
      expect(existsSync(join(staged.appDir, "SConscript"))).toBe(true);
      expect(existsSync(join(staged.appDir, "Kconfig"))).toBe(true);
      expect(existsSync(join(staged.appDir, "main.c"))).toBe(true);
      expect(existsSync(join(staged.appDir, "aic_d125_demo132_host.h"))).toBe(true);
      expect(existsSync(staged.defconfigPath)).toBe(true);

      const defconfig = readFileSync(staged.defconfigPath, "utf8");
      expect(defconfig).toContain("CONFIG_AIC_GE_CMDQ=y");
      expect(defconfig).toContain("# CONFIG_RT_USING_PM is not set");
      expect(defconfig).toContain("CONFIG_AIC_GE_CMDQ_BUF_LENGTH=32768");
      expect(defconfig).not.toContain("CONFIG_AIC_GE_CMDQ_BUF_LENGTH=16384");
      expect(defconfig).toContain("CONFIG_D125_SENSOR=y");
      expect(defconfig).toContain("CONFIG_POCKETJS_AIC_HEAP_KB=10240");

      const genC = readFileSync(join(staged.appDir, "pocket_modules_gen.c"), "utf8");
      expect(genC).toContain("d125_sensor_init();");
      expect(genC).toContain("d125_sensor_guest_ready(context, js_ctx);");
      expect(genC).toContain("d125_sensor_before_frame(context);");
      expect(genC).toContain("d125_sensor_before_present(context, runtime)");
      expect(genC).toContain("d125_sensor_after_frame(context, status);");

      const autolinkPy = readFileSync(join(staged.appDir, "autolink_scons.py"), "utf8");
      expect(autolinkPy).toContain("aic_d125_bsp.c");
      expect(autolinkPy).toContain("d125_sensor.c");

      // Also verify staging with zero extra modules or defconfig overrides
      const baseStaged = stageAicApp({
        spec: {
          id: "aic-d125-demo132",
          title: "ArtInChip D125CxR-DEMO-V1.0",
          chip: "d12p",
          board: "demo132-nor",
          kernel: "rt-thread",
          app: "pocketjs",
          root: aicD125Demo132.root!,
          host: "pocket.host.json",
          hostMain: "host/main.c",
          defconfig: ["defconfig"],
          baseModules: [aicD125Demo132Bsp],
        },
        modules: [aicD125Demo132Bsp],
        extraDefconfig: [],
        outdir: join(tmp, "base-out"),
      });
      const baseDefconfig = readFileSync(baseStaged.defconfigPath, "utf8");
      expect(baseDefconfig).toContain("CONFIG_AIC_GE_CMDQ_BUF_LENGTH=16384");
      expect(baseDefconfig).toContain('CONFIG_PRJ_APP="pocketjs"');

      // Bare-mode syncAutolink emits autolink_scons.py, defconfig, and dispatcher
      const syncDir = join(tmp, "autolink");
      const files = composed.syncAutolink(syncDir);
      expect(files.length).toBe(4);
      expect(existsSync(join(syncDir, "autolink_scons.py"))).toBe(true);
      expect(existsSync(join(syncDir, "defconfig"))).toBe(true);
    } finally {
      rmSync(tmp, { recursive: true, force: true });
    }
  });

  test("parseAicFlashArgs parses port, baud, upgcmd, flags, and rejects unknown options", () => {
    const parsed = parseAicFlashArgs([
      "--port",
      "/dev/ttyCH343USB0",
      "-b",
      "115200",
      "--upgcmd",
      "/opt/luban-lite/tools/scripts/upgcmd",
      "--no-trigger",
      "--no-reset",
      "--dry-run",
    ]);
    expect(parsed.port).toBe("/dev/ttyCH343USB0");
    expect(parsed.baud).toBe(115200);
    expect(parsed.upgcmd).toBe("/opt/luban-lite/tools/scripts/upgcmd");
    expect(parsed.trigger).toBe(false);
    expect(parsed.reset).toBe(false);
    expect(parsed.dryRun).toBe(true);
    expect(() => parseAicFlashArgs(["--unknown"])).toThrow("unknown aic deploy option");
  });
});
