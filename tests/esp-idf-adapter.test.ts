import { describe, expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { isHostTarget } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "../core/index.ts";
import {
  discoverAotModel,
  generateAotWorkspace,
  stageEspIdfProject,
} from "../kits/esp-idf/index.ts";
import { m5stackAtomS3, m5stackAtomS3Peripherals } from "../targets/m5stack-atoms3/index.ts";
import { m5stackCoreP4X } from "../targets/m5stack-corep4x/index.ts";
import { m5stackPaperMono } from "../targets/m5stack-papermono/index.ts";
import { m5stackPaperS3 } from "../targets/m5stack-papers3/index.ts";
import { m5stackStickS3, m5stackStickS3Peripherals } from "../targets/m5stack-sticks3/index.ts";
import { m5stackStopwatch, m5stackStopwatchHost } from "../targets/m5stack-stopwatch/index.ts";
import { sugaratRound } from "../targets/sugarat-esp32s3-round/index.ts";
import { m5stackTab5, m5stackTab5Peripherals } from "../targets/m5stack-tab5/index.ts";

describe("M5Stack composable board targets", () => {
  const allTargets = [
    m5stackTab5,
    m5stackStopwatch,
    m5stackStickS3,
    m5stackCoreP4X,
    m5stackAtomS3,
    m5stackPaperMono,
    m5stackPaperS3,
    sugaratRound,
  ];

  test("every board target implements PocketHostTarget and ComposableHostTarget", () => {
    for (const target of allTargets) {
      expect(isHostTarget(target)).toBe(true);
      expect(target.platform).toBe("esp-idf");
      expect(typeof target.compose).toBe("function");
      expect(typeof target.syncAutolink).toBe("function");
      expect(existsSync(resolve(target.root!, target.host))).toBe(true);
    }
  });

  test("AtomS3 rejects JS mode (no PSRAM, AOT-only)", () => {
    expect(m5stackAtomS3.build?.input).toBe("aot");
    expect(() => m5stackAtomS3.compose({ mode: "js" })).toThrow(/does not support "js" mode/);
  });

  test("composing custom product native plugin merges components, hooks, sdkconfig, and idf deps", () => {
    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-compose-"));
    try {
      const badgePlugin = defineNativeModule({
        id: "stopwatch-badge",
        root: dir,
        depends: [m5stackStopwatchHost],
        espIdf: {
          components: ["native/badge"],
          requires: ["badge"],
          sdkconfig: ["CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024"],
          idfDependencies: { "espressif/esp_jpeg": "1.3.2" },
        },
        hooks: {
          headers: ["badge_plugin.h"],
          init: "badge_init",
          onAppStart: "badge_set_app",
          beforeFrame: "badge_before_frame",
          onRequest: "badge_on_request",
        },
        bridge: {
          fields: ["badgeSlots", "badgeActive"],
          events: [{ event: "badgeClosed", field: "badgeClosed", op: "increment" }],
        },
      });

      const composed = m5stackStopwatch.compose({
        mode: "aot",
        modules: [badgePlugin],
      });

      expect(composed.build?.input).toBe("aot");
      const outDir = join(dir, "autolink");
      const written = composed.syncAutolink(outDir);
      expect(written.length).toBeGreaterThanOrEqual(5);

      const cmake = readFileSync(join(outDir, "autolink.cmake"), "utf8");
      expect(cmake).toContain("pocket_app");
      expect(cmake).toContain("m5_bsp_stopwatch");
      expect(cmake).toContain("native/badge");

      const sdkconfig = readFileSync(join(outDir, "sdkconfig.defaults"), "utf8");
      expect(sdkconfig).toContain('CONFIG_IDF_TARGET="esp32s3"');
      expect(sdkconfig).toContain("CONFIG_POCKET_APP_MODE_AOT=y");
      expect(sdkconfig).toContain("CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024");

      const yml = readFileSync(join(outDir, "idf_component.yml"), "utf8");
      expect(yml).toContain('espressif/esp_jpeg: "1.3.2"');

      const genC = readFileSync(join(outDir, "pocket_modules_gen.c"), "utf8");
      expect(genC).toContain('#include "badge_plugin.h"');
      expect(genC).toContain("badge_init();");
      expect(genC).toContain("badge_set_app(app);");
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });

  test("AOT workspace codegen auto-discovers AppModel device accessors and filters unused board fields", () => {
    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-aot-gen-"));
    try {
      const aotDir = join(dir, "aot");
      mkdirSync(aotDir, { recursive: true });
      writeFileSync(
        join(aotDir, "app_model.rs"),
        `pub struct AppModel {}
impl AppModel {
  pub fn device_batteryLevel_mut(&mut self) -> &mut i32 { unimplemented!() }
  pub fn device_powerClicks_mut(&mut self) -> &mut i32 { unimplemented!() }
  pub fn device_wifiSsids_mut(&mut self) -> &mut microts::Vec<microts::String> { unimplemented!() }
  pub fn device_requests_mut(&mut self) -> &mut Vec<String> { unimplemented!() }
}
`,
      );
      const discovered = discoverAotModel(aotDir);
      expect(discovered.hasModel).toBe(true);
      expect(discovered.hasRequests).toBe(true);
      expect(discovered.deviceFields).toEqual(["batteryLevel", "powerClicks", "wifiSsids"]);
      expect(discovered.assignableFields).toEqual(["batteryLevel", "powerClicks"]);

      const ws = generateAotWorkspace({
        workspaceDir: join(dir, "ws"),
        pocketjsRoot: "/fake/pocketjs",
        aotDir,
        appName: "sticks3-mini",
        bridge: {
          fields: ["batteryLevel", "unusedAccelX"],
          fieldTypes: {},
          events: [
            { event: "powerKey", field: "powerClicks", op: "increment" },
            { event: "unusedEv", field: "unusedField", op: "increment" },
          ],
        },
        images: "in-place",
        textureBudget: 32768,
      });

      const libRs = readFileSync(join(ws, "src/lib.rs"), "utf8");
      expect(libRs).toContain('"batteryLevel" => device_batteryLevel_mut');
      expect(libRs).not.toContain("unusedAccelX");
      expect(libRs).toContain('"powerKey" => { *model.device_powerClicks_mut() += 1; true }');
      expect(libRs).not.toContain("unusedEv");
      expect(libRs).toContain("load_images_in_place(&mut ui);");
      expect(libRs).toContain("set_texture_budget(32768)");
      expect(libRs).toContain("Some(self.0.model.device_requests_mut())");

      const cargoToml = readFileSync(join(ws, "Cargo.toml"), "utf8");
      expect(cargoToml).toContain("[workspace]");
      expect(cargoToml).toContain('name = "pocket_aot_app"');
      expect(cargoToml).toContain("/fake/pocketjs/engine/microts-runtime");
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });

  test("AOT workspace codegen gives an app without a compiled model a NoModel and binds no bridge data", () => {
    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-aot-nomodel-"));
    try {
      // MicroTS output of an app without `model: "compiled"`: views, no AppModel.
      const aotDir = join(dir, "aot");
      mkdirSync(aotDir, { recursive: true });
      writeFileSync(join(aotDir, "app.rs"), "pub trait AppViewModel {}\npub struct AppApp<M, H>(M, H);\n");
      expect(discoverAotModel(aotDir).hasModel).toBe(false);

      const ws = generateAotWorkspace({
        workspaceDir: join(dir, "ws"),
        pocketjsRoot: "/fake/pocketjs",
        aotDir,
        appName: "tab5-plain",
        bridge: {
          fields: ["pointerX", "hostAttached"],
          fieldTypes: {},
          events: [{ event: "powerKey", field: "powerClicks", op: "increment" }],
        },
      });

      const libRs = readFileSync(join(ws, "src/lib.rs"), "utf8");
      expect(libRs).toContain("pub struct NoModel;");
      expect(libRs).toContain("impl generated::AppViewModel for NoModel {}");
      expect(libRs).toContain("type App = generated::AppApp<NoModel, AotHost>;");
      expect(libRs).toContain("            NoModel,\n");
      expect(libRs).not.toContain("AppApp<(), AotHost>");
      expect(libRs).not.toContain("device_fields");
      expect(libRs).not.toContain("device_pointerX_mut");
      expect(libRs).not.toContain("powerKey");
      expect(libRs).toContain("        None");
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });

  test("stageEspIdfProject generates complete staging project and detects mode switches", () => {
    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-stage-"));
    try {
      const outdir = join(dir, "out");
      const first = stageEspIdfProject({
        spec: {
          id: "m5stack-tab5",
          title: "Tab5",
          chip: "esp32p4",
          root: m5stackTab5.root!,
          defaultMode: "js",
          baseModules: [...m5stackTab5.modules],
          partitions: "partitions.csv",
          sdkconfigDefaults: ["sdkconfig.defaults"],
          mainEntry: "host/main.c",
        },
        mode: "js",
        modules: [...m5stackTab5.compose({ modules: [m5stackTab5Peripherals] }).modules],
        extraSdkconfig: [],
        partitionsPath: resolve(m5stackTab5.root!, "partitions.csv"),
        outdir,
        appName: "tab5-test",
        pocketjsRoot: "/fake/pocketjs",
        profileDir: outdir,
        bundlePath: join(outdir, "app.pkb"),
      });
      expect(first.sdkconfigChanged).toBe(true);
      expect(existsSync(join(first.projectDir, "CMakeLists.txt"))).toBe(true);
      expect(existsSync(join(first.projectDir, "main/main.c"))).toBe(true);
      expect(readFileSync(join(first.projectDir, "sdkconfig.defaults"), "utf8")).toContain(
        "CONFIG_POCKET_APP_MODE_JS=y",
      );

      // Re-staging with identical mode & config keeps sdkconfig untouched.
      const second = stageEspIdfProject({
        spec: {
          id: "m5stack-tab5",
          title: "Tab5",
          chip: "esp32p4",
          root: m5stackTab5.root!,
          defaultMode: "js",
          baseModules: [...m5stackTab5.modules],
          partitions: "partitions.csv",
          sdkconfigDefaults: ["sdkconfig.defaults"],
          mainEntry: "host/main.c",
        },
        mode: "js",
        modules: [...m5stackTab5.compose({ modules: [m5stackTab5Peripherals] }).modules],
        extraSdkconfig: [],
        partitionsPath: resolve(m5stackTab5.root!, "partitions.csv"),
        outdir,
        appName: "tab5-test",
        pocketjsRoot: "/fake/pocketjs",
        profileDir: outdir,
        bundlePath: join(outdir, "app.pkb"),
      });
      expect(second.sdkconfigChanged).toBe(false);

      // Switching to AOT invalidates sdkconfig cleanly and emits AOT workspace.
      const third = stageEspIdfProject({
        spec: {
          id: "m5stack-tab5",
          title: "Tab5",
          chip: "esp32p4",
          root: m5stackTab5.root!,
          defaultMode: "js",
          baseModules: [...m5stackTab5.modules],
          partitions: "partitions.csv",
          sdkconfigDefaults: ["sdkconfig.defaults"],
          mainEntry: "host/main.c",
        },
        mode: "aot",
        modules: [...m5stackTab5.compose({ modules: [m5stackTab5Peripherals] }).modules],
        extraSdkconfig: [],
        partitionsPath: resolve(m5stackTab5.root!, "partitions.csv"),
        outdir,
        appName: "tab5-test",
        pocketjsRoot: "/fake/pocketjs",
        profileDir: outdir,
        aotDir: join(outdir, "aot"),
      });
      expect(third.sdkconfigChanged).toBe(true);
      expect(third.aotCrateDir).toBeDefined();
      expect(readFileSync(join(third.projectDir, "sdkconfig.defaults"), "utf8")).toContain(
        "CONFIG_POCKET_APP_MODE_AOT=y",
      );
      expect(readFileSync(join(third.projectDir, "main/CMakeLists.txt"), "utf8")).toContain(
        "AOT_CRATE",
      );
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });

  test("tools/sync.ts CLI generates Bare-mode autolink files from pocket.host.config.ts", () => {
    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-sync-cli-"));
    try {
      const cfg = join(dir, "pocket.host.config.ts");
      const targetsRoot = resolve(import.meta.dir, "..");
      mkdirSync(join(dir, "node_modules/@pocketjs"), { recursive: true });
      symlinkSync(
        resolve(targetsRoot, "node_modules/@pocketjs/framework"),
        join(dir, "node_modules/@pocketjs/framework"),
      );
      writeFileSync(
        cfg,
        `import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackAtomS3, m5stackAtomS3Peripherals } from ${JSON.stringify(resolve(targetsRoot, "targets/m5stack-atoms3/index.ts"))};
import { m5stackStickS3, m5stackStickS3Peripherals } from ${JSON.stringify(resolve(targetsRoot, "targets/m5stack-sticks3/index.ts"))};
export default defineHostConfig({
  hosts: [
    m5stackAtomS3.compose({ modules: [m5stackAtomS3Peripherals] }),
    m5stackStickS3.compose({ modules: [m5stackStickS3Peripherals] }),
  ],
});
`,
      );
      const pocketjsRoot = join(dir, "pocketjs");
      mkdirSync(join(pocketjsRoot, "platforms/esp-idf/pocket_runtime"), { recursive: true });
      const outDir = join(dir, "autolink-out");
      const run = Bun.spawnSync(
        ["bun", resolve(targetsRoot, "tools/sync.ts"), "--config", cfg, "--out", outDir],
        { stdout: "pipe", stderr: "pipe", env: { ...process.env, POCKETJS_ROOT: pocketjsRoot } },
      );
      expect(run.success, run.stderr.toString()).toBe(true);
      expect(existsSync(join(outDir, "m5stack-atoms3/autolink.cmake"))).toBe(true);
      expect(readFileSync(join(outDir, "m5-sticks3/autolink.cmake"), "utf8")).toContain(
        `if(NOT DEFINED POCKETJS_ROOT AND NOT DEFINED ENV{POCKETJS_ROOT})\n    set(POCKETJS_ROOT "${pocketjsRoot}")\nendif()`,
      );
      expect(readFileSync(join(outDir, "m5stack-atoms3/pocket_modules_gen.c"), "utf8")).toContain(
        "m5_atoms3_peripherals_buttons",
      );
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });
});
