import { describe, expect, test } from "bun:test";
import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { collectBridgeSchema, collectDrivers, generateAutolinkArtifacts } from "../core/index.ts";
import { stageEspIdfProject } from "../kits/esp-idf/adapter.ts";
import { sugaratRound, sugaratRoundBsp, sugaratRoundDrivers } from "../targets/sugarat-esp32s3-round/index.ts";

const root = resolve(import.meta.dir, "../targets/sugarat-esp32s3-round");

describe("Sugarat round badge target", () => {
  test("host contract: 360x360, touch, and the driver capabilities of its base modules", () => {
    expect(sugaratRound.id).toBe("sugarat-esp32s3-round");
    expect(sugaratRound.build?.input).toBe("bundle");
    expect(sugaratRound.compose({ mode: "aot" }).build?.input).toBe("aot");
    const base = JSON.parse(readFileSync(join(root, "pocket.host.json"), "utf8"));
    expect(base.display.logicalViewports).toEqual([[360, 360]]);
    const host = JSON.parse(readFileSync(resolve(sugaratRound.root!, sugaratRound.host), "utf8"));
    expect(host.capabilities).toEqual([
      "input.touch",
      "text.glyphs.baked",
      "driver.battery",
      "driver.backlight",
      "driver.tone",
      "driver.power",
      "driver.imu",
      "driver.button",
    ]);
    expect(Object.keys(sugaratRound).sort()).toEqual(["build", "host", "kind", "root", "title"]);
  });

  test("driver instances and their bridge names", () => {
    const drivers = collectDrivers(sugaratRound.modules);
    expect(drivers.map((d) => `${d.binding.name}:${d.binding.interface.id}`)).toEqual([
      "battery:battery",
      "backlight:backlight",
      "tone:tone",
      "power:power",
      "imu:imu",
      "key:button",
    ]);
    const schema = collectBridgeSchema(sugaratRound.modules);
    expect(schema.fieldTypes).toMatchObject({ battery_level: "i32", imu_accel: "f32[]", key_pressed: "bool" });
  });

  test("the C module defines every method function the generated header declares", () => {
    const header = generateAutolinkArtifacts(sugaratRound.modules, "esp-idf").get(
      "pocket_drivers/include/pocket_drivers_gen.h",
    )!;
    const declared = [...header.matchAll(/^void (pocket_drv_\w+)\(/gm)].map((m) => m[1]);
    const source = readFileSync(join(root, "modules/sugarat_round_drivers/src/drivers.c"), "utf8");
    const defined = [...source.matchAll(/^void (pocket_drv_\w+)\(.*\) \{/gm)].map((m) => m[1]);
    expect(declared.length).toBe(8);
    expect(defined.sort()).toEqual(declared.sort());
  });

  test("the BSP does not depend on PocketJS", () => {
    const dir = join(root, "bsp/sugarat_round_bsp");
    const files = (sub: string): string[] =>
      readdirSync(join(dir, sub), { withFileTypes: true }).flatMap((e) =>
        e.isDirectory() ? files(join(sub, e.name)) : [join(dir, sub, e.name)],
      );
    for (const file of [...files("src"), ...files("include")]) {
      expect(readFileSync(file, "utf8")).not.toMatch(/#include\s+"pocket_/);
    }
    expect(sugaratRoundBsp.drivers).toBeUndefined();
    expect(sugaratRoundDrivers.depends).toEqual([sugaratRoundBsp]);
  });

  test("staging writes the host entry, the board defaults and the pocket_drivers component", () => {
    const outdir = mkdtempSync(join(tmpdir(), "pocket-sugarat-"));
    try {
      stageEspIdfProject({
        spec: {
          id: "sugarat-esp32s3-round",
          title: "Sugarat",
          chip: "esp32s3",
          root,
          defaultMode: "js",
          baseModules: [sugaratRoundDrivers],
          partitions: "partitions.csv",
          sdkconfigDefaults: ["sdkconfig.defaults"],
          mainEntry: "host/main.c",
        },
        mode: "js",
        modules: sugaratRound.modules,
        extraSdkconfig: [],
        partitionsPath: join(root, "partitions.csv"),
        outdir,
        appName: "app",
        pocketjsRoot: "/pocketjs",
        profileDir: outdir,
      });
      const project = join(outdir, "idf-project");
      expect(readFileSync(join(project, "main/main.c"), "utf8")).toContain("sugarat_round_init(&board_config, &board)");
      expect(readFileSync(join(project, "sdkconfig.defaults"), "utf8")).toContain("CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y");
      expect(existsSync(join(project, "pocket_drivers/include/pocket_drivers_gen.h"))).toBe(true);
      expect(readFileSync(join(project, "autolink.cmake"), "utf8")).toContain("sugarat_round_drivers");
    } finally {
      rmSync(outdir, { recursive: true, force: true });
    }
  });
});
