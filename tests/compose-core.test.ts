import { describe, expect, test } from "bun:test";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import {
  collectBridgeSchema,
  defineNativeModule,
  generateAutolinkArtifacts,
  generateModuleDispatcher,
  mergeKconfigLines,
  resolveModules,
} from "../core/index.ts";

describe("core composition: module DAG resolution", () => {
  test("topologically sorts diamond dependencies and deduplicates cleanly", () => {
    const bsp = defineNativeModule({ id: "bsp", root: "/pkg/bsp" });
    const host = defineNativeModule({ id: "host", root: "/pkg/host", depends: [bsp] });
    const audio = defineNativeModule({ id: "audio", root: "/pkg/audio", depends: [bsp] });
    const plugin = defineNativeModule({ id: "plugin", root: "/app/plugin", depends: [host, audio] });

    const ordered = resolveModules([plugin, audio, bsp]);
    expect(ordered.map((m) => m.id)).toEqual(["bsp", "host", "audio", "plugin"]);
  });

  test("rejects conflicting module ids with different roots", () => {
    const a = defineNativeModule({ id: "sensor", root: "/pkg/a" });
    const b = defineNativeModule({ id: "sensor", root: "/pkg/b" });
    expect(() => resolveModules([a, b])).toThrow(/conflicting native module id "sensor"/);
  });

  test("rejects dependency cycles", () => {
    const a: any = defineNativeModule({ id: "mod-a", root: "/pkg/a" });
    const b: any = defineNativeModule({ id: "mod-b", root: "/pkg/b", depends: [a] });
    // Construct a synthetic cycle to test cycle detection.
    const cyclicA = { ...a, depends: [b] };
    expect(() => resolveModules([cyclicA])).toThrow(/dependency cycle/);
  });

  test("collects and validates bridge schemas across modules", () => {
    const modA = defineNativeModule({
      id: "mod-a",
      root: "/pkg/a",
      bridge: {
        fields: { battery: "i32", charging: "bool" },
        events: [{ event: "powerKey", field: "powerClicks", op: "increment" }],
      },
    });
    const modB = defineNativeModule({
      id: "mod-b",
      root: "/pkg/b",
      bridge: { fields: ["charging", "clock"] },
    });
    const schema = collectBridgeSchema([modA, modB], {
      fields: ["custom"],
      events: [{ event: "uartRx", field: "uartRx", op: "push" }],
    });
    expect(schema.fields).toEqual(["battery", "charging", "clock", "custom"]);
    expect(schema.events.map((e) => e.event)).toEqual(["powerKey", "uartRx"]);

    const conflict = defineNativeModule({
      id: "mod-c",
      root: "/pkg/c",
      bridge: { fields: { battery: "string" } },
    });
    expect(() => collectBridgeSchema([modA, conflict])).toThrow(/conflicting bridge field type/);
  });
});

describe("core codegen: C hook dispatcher & host C11 compilation", () => {
  test("compiles generated pocket_modules_gen.c with -Wall -Wextra -Werror and dispatches in order", () => {
    const mod1 = defineNativeModule({
      id: "first",
      root: "/pkg/first",
      hooks: {
        headers: ["test_hooks.h"],
        init: "mod1_init",
        onAppStart: "mod1_start",
        beforeFrame: "mod1_before",
        afterFrame: "mod1_after",
        onRequest: "mod1_req",
        buttons: "mod1_btn",
      },
    });
    const mod2 = defineNativeModule({
      id: "second",
      root: "/pkg/second",
      depends: [mod1],
      hooks: {
        headers: ["test_hooks.h"],
        init: "mod2_init",
        beforeFrame: "mod2_before",
        buttons: "mod2_btn",
      },
    });

    const gen = generateModuleDispatcher([mod2]);
    expect(gen.source).toContain("mod1_init();");
    expect(gen.source).toContain("mod2_init();");
    expect(gen.source.indexOf("mod1_init")).toBeLessThan(gen.source.indexOf("mod2_init"));
    expect(gen.source).toContain("return true;");
    // The dispatcher header is shared by every platform: it declares the host
    // types as opaque tags and includes no platform header.
    expect(gen.header).not.toMatch(/#include "|__has_include/);
    expect(gen.header).toContain("struct pocket_app_request;");

    const cc =Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");
    if (!cc) return;

    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-dispatch-"));
    try {
      writeFileSync(join(dir, "pocket_modules_gen.h"), gen.header);
      writeFileSync(join(dir, "pocket_modules_gen.c"), gen.source);
      writeFileSync(
        join(dir, "test_hooks.h"),
        `#pragma once
#include <stddef.h>
#include <stdint.h>
/* Same shape as pocket_app/app.h and pocket_app/bridge.h: tagged structs
 * behind typedefs, defined after pocket_modules_gen.h declared the tags. */
typedef struct pocket_app pocket_app;
typedef struct pocket_app_request {
  size_t argc;
} pocket_app_request;
void mod1_init(void);
void mod2_init(void);
void mod1_start(pocket_app *app);
void mod1_before(void *ctx);
void mod2_before(void *ctx);
void mod1_after(void *ctx, int32_t status);
void mod1_req(void *ctx, const pocket_app_request *req);
uint32_t mod1_btn(void *ctx);
uint32_t mod2_btn(void *ctx);
`,
      );
      writeFileSync(
        join(dir, "driver.c"),
        `#include "pocket_modules_gen.h"
#include "test_hooks.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static char logbuf[128];
static void append(const char *s) { strcat(logbuf, s); }

void mod1_init(void) { append("1i;"); }
void mod2_init(void) { append("2i;"); }
void mod1_start(pocket_app *app) { (void)app; append("1s;"); }
void mod1_before(void *ctx) { (void)ctx; append("1b;"); }
void mod2_before(void *ctx) { (void)ctx; append("2b;"); }
void mod1_after(void *ctx, int32_t status) { (void)ctx; if (status == 0) append("1a;"); }
void mod1_req(void *ctx, const pocket_app_request *req) { (void)ctx; (void)req; append("1r;"); }
uint32_t mod1_btn(void *ctx) { (void)ctx; return 0x01u; }
uint32_t mod2_btn(void *ctx) { (void)ctx; return 0x04u; }

int main(void) {
  assert(pocket_modules_has_buttons());
  pocket_modules_init();
  pocket_modules_on_app_start(NULL);
  pocket_modules_before_frame(NULL);
  pocket_modules_after_frame(NULL, 0);
  pocket_modules_on_request(NULL, NULL);
  uint32_t btns = pocket_modules_buttons(NULL);
  assert(btns == 0x05u);
  assert(strcmp(logbuf, "1i;2i;1s;1b;2b;1a;1r;") == 0);
  puts("ok");
  return 0;
}
`,
      );
      const bin = join(dir, "driver");
      const compile = Bun.spawnSync(
        [cc, "-std=c11", "-Wall", "-Wextra", "-Werror", join(dir, "pocket_modules_gen.c"), join(dir, "driver.c"), "-I", dir, "-o", bin],
        { stderr: "pipe" },
      );
      expect(compile.success, compile.stderr.toString()).toBe(true);
      const run = Bun.spawnSync([bin], { stdout: "pipe" });
      expect(run.success).toBe(true);
      expect(run.stdout.toString().trim()).toBe("ok");
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });
});

describe("core codegen: multi-build-system autolink manifests", () => {
  const multiSdkMod = defineNativeModule({
    id: "sensor-pack",
    root: "/workspace/modules/sensor-pack",
    espIdf: {
      components: ["esp/sensor_comp"],
      requires: ["sensor_comp"],
      sdkconfig: ["CONFIG_SENSOR_HZ=100"],
      idfDependencies: { "espressif/esp_jpeg": "1.3.2" },
    },
    sifli: {
      sconscripts: ["sifli/sensor"],
      includeDirs: ["sifli/include"],
      projConf: ["CONFIG_SENSOR_SIFLI=y"],
    },
    cmake: {
      subdirectories: ["cmake/sensor"],
      linkTargets: ["pocket_sensor"],
      includeDirs: ["cmake/include"],
      definitions: { POCKET_SENSOR: "1" },
    },
    zephyr: {
      moduleDirs: ["zephyr/module"],
      prjConf: ["CONFIG_SENSOR_ZEPHYR=y"],
      dtsOverlays: ["zephyr/sensor.overlay"],
    },
    cargo: {
      crates: { "pocket-sensor": "rust/pocket-sensor" },
      features: ["sensor-i2c"],
    },
  });

  test("emits esp-idf, sifli (SCons), cmake, zephyr, and cargo autolink files", () => {
    const esp = generateAutolinkArtifacts([multiSdkMod], "esp-idf", {
      extraKconfig: ["CONFIG_SENSOR_HZ=200"],
    });
    expect(esp.get("autolink.cmake")).toContain("/workspace/modules/sensor-pack/esp/sensor_comp");
    expect(esp.get("sdkconfig.defaults")).toContain("CONFIG_SENSOR_HZ=200");
    expect(esp.get("sdkconfig.defaults")).not.toContain("CONFIG_SENSOR_HZ=100");
    expect(esp.get("idf_component.yml")).toContain('espressif/esp_jpeg: "1.3.2"');

    const sifli = generateAutolinkArtifacts([multiSdkMod], "sifli");
    expect(sifli.get("autolink_scons.py")).toContain("/workspace/modules/sensor-pack/sifli/sensor");
    expect(sifli.get("autolink_scons.py")).toContain("def pocket_autolink(env, objs, obj_dir=None):");
    expect(sifli.get("proj.conf")).toContain("CONFIG_SENSOR_SIFLI=y");

    const cmake = generateAutolinkArtifacts([multiSdkMod], "cmake");
    expect(cmake.get("autolink.cmake")).toContain("add_subdirectory");
    expect(cmake.get("autolink.cmake")).toContain("pocket_sensor");
    expect(cmake.get("autolink.cmake")).toContain("POCKET_SENSOR=1");

    const zephyr = generateAutolinkArtifacts([multiSdkMod], "zephyr");
    expect(zephyr.get("autolink.cmake")).toContain("ZEPHYR_EXTRA_MODULES");
    expect(zephyr.get("autolink.cmake")).toContain("DTC_OVERLAY_FILE");
    expect(zephyr.get("prj.conf")).toContain("CONFIG_SENSOR_ZEPHYR=y");

    const cargo = generateAutolinkArtifacts([multiSdkMod], "cargo");
    expect(cargo.get("autolink_cargo.toml")).toContain('pocket-sensor = { path = "/workspace/modules/sensor-pack/rust/pocket-sensor" }');
    expect(cargo.get("autolink_cargo.toml")).toContain('"sensor-i2c"');
  });

  test("mergeKconfigLines applies last-definition-wins including 'is not set'", () => {
    const merged = mergeKconfigLines([
      "CONFIG_SPIRAM=y",
      "CONFIG_POCKET_APP_MODE_JS=y",
      "# CONFIG_SPIRAM is not set",
    ]);
    expect(merged).toContain("# CONFIG_SPIRAM is not set");
    expect(merged).not.toContain("CONFIG_SPIRAM=y");
    expect(merged).toContain("CONFIG_POCKET_APP_MODE_JS=y");
  });
});
