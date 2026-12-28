import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { isHostTarget } from "@pocketjs/framework/host-config";
import { collectBridgeSchema, collectDrivers, generateAutolinkArtifacts } from "../core/index.ts";
import { stageEspIdfProject } from "../kits/esp-idf/adapter.ts";
import {
  m5stackPaperMono,
  m5stackPaperMonoBsp,
  m5stackPaperMonoDrivers,
  m5stackPaperMonoHost,
} from "../targets/m5stack-papermono/index.ts";

const root = resolve(import.meta.dir, "../targets/m5stack-papermono");
const bsp = join(root, "bsp/m5_bsp_papermono");
const host = join(root, "host/m5_target_papermono");
const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");

// The C programs assert; a failed check exits non-zero and prints the condition.
describe.skipIf(!cc)("PaperMono C code on the host", () => {
  const dir = mkdtempSync(join(tmpdir(), "pocket-targets-papermono-"));
  const diff = join(dir, "diff");
  const tone = join(dir, "tone");

  const compile = (args: string[], out: string) => {
    const run = Bun.spawnSync(
      [
        cc!, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
        "-I", join(bsp, "include"), ...args, "-lm", "-o", out,
      ],
      { stderr: "pipe" },
    );
    expect(run.success, run.stderr.toString()).toBe(true);
  };

  beforeAll(() => {
    compile(
      ["-I", join(host, "src"), join(host, "src/tone.c"), join(import.meta.dir, "papermono-tone.c")],
      tone,
    );
    compile(
      [
        "-I", join(bsp, "src"), "-I", join(host, "src"),
        join(bsp, "src/epd_diff.c"), join(host, "src/tone.c"), join(import.meta.dir, "papermono-diff.c"),
      ],
      diff,
    );
  });
  afterAll(() => rmSync(dir, { recursive: true, force: true }));

  test("tone mapping has the ink of every gray, and one bit while it moves", () => {
    const run = Bun.spawnSync([tone], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("1bpp updates pair the last completed scan with the latest committed image", () => {
    const run = Bun.spawnSync([diff], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });
});

describe("M5Stack PaperMono target", () => {
  test("host contract: 480x800, touch, two keys and the driver capabilities", () => {
    expect(isHostTarget(m5stackPaperMono)).toBe(true);
    expect(m5stackPaperMono.id).toBe("m5stack-papermono");
    expect(m5stackPaperMono.build?.input).toBe("bundle");
    expect(m5stackPaperMono.compose({ mode: "aot" }).build?.input).toBe("aot");
    const base = JSON.parse(readFileSync(join(root, "pocket.host.json"), "utf8"));
    expect(base.display.logicalViewports).toEqual([[480, 800]]);
    const contract = JSON.parse(
      readFileSync(resolve(m5stackPaperMono.root!, m5stackPaperMono.host), "utf8"),
    );
    expect(contract.capabilities).toEqual([
      ...base.capabilities,
      "driver.battery",
      "driver.backlight",
      "driver.tone",
      "driver.power",
      "driver.m5stack.epaper",
    ]);
    expect(Object.keys(m5stackPaperMono).sort()).toEqual(["build", "host", "kind", "root", "title"]);
  });

  test("driver instances and their bridge names", () => {
    const drivers = collectDrivers(m5stackPaperMono.modules);
    expect(drivers.map((d) => `${d.binding.name}:${d.binding.interface.id}`)).toEqual([
      "battery:battery",
      "backlight:backlight",
      "tone:tone",
      "power:power",
      "epaper:m5stack.epaper",
    ]);
    expect(collectBridgeSchema(m5stackPaperMono.modules).fieldTypes).toMatchObject({
      battery_level: "i32",
      backlight_level: "i32",
      epaper_rate: "i32",
      epaper_writeUs: "i32",
    });
  });

  test("the C module defines every method function the generated header declares", () => {
    const header = generateAutolinkArtifacts(m5stackPaperMono.modules, "esp-idf").get(
      "pocket_drivers/include/pocket_drivers_gen.h",
    )!;
    const declared = [...header.matchAll(/^void (pocket_drv_\w+)\(/gm)].map((m) => m[1]);
    const source = readFileSync(join(root, "modules/m5_papermono_drivers/src/drivers.c"), "utf8");
    const defined = [...source.matchAll(/^void (pocket_drv_\w+)\(/gm)].map((m) => m[1]);
    expect(declared).toContain("pocket_drv_epaper_clean");
    expect(defined.sort()).toEqual(declared.sort());
  });

  test("the BSP does not depend on PocketJS", () => {
    const files = (dir: string): string[] =>
      readdirSync(dir, { withFileTypes: true }).flatMap((e) =>
        e.isDirectory() ? files(join(dir, e.name)) : [join(dir, e.name)],
      );
    for (const file of [...files(join(bsp, "src")), ...files(join(bsp, "include"))]) {
      expect(readFileSync(file, "utf8")).not.toMatch(/#include\s+["<]pocket_/);
    }
    expect(m5stackPaperMonoBsp.depends ?? []).toEqual([]);
    expect(m5stackPaperMonoHost.depends).toEqual([m5stackPaperMonoBsp]);
    expect(m5stackPaperMonoDrivers.depends).toEqual([m5stackPaperMonoHost]);
  });

  test("staging writes the host entry, the board defaults and every component", () => {
    const outdir = mkdtempSync(join(tmpdir(), "pocket-papermono-"));
    try {
      stageEspIdfProject({
        spec: {
          id: "m5stack-papermono",
          title: "PaperMono",
          chip: "esp32s3",
          root,
          defaultMode: "js",
          baseModules: [m5stackPaperMonoDrivers],
          partitions: "partitions.csv",
          sdkconfigDefaults: ["sdkconfig.defaults"],
          mainEntry: "host/main.c",
        },
        mode: "js",
        modules: m5stackPaperMono.modules,
        extraSdkconfig: [],
        partitionsPath: join(root, "partitions.csv"),
        outdir,
        appName: "app",
        pocketjsRoot: "/pocketjs",
        profileDir: outdir,
      });
      const project = join(outdir, "idf-project");
      expect(readFileSync(join(project, "main/main.c"), "utf8")).toContain("m5_papermono_init()");
      expect(readFileSync(join(project, "sdkconfig.defaults"), "utf8")).toContain(
        "CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y",
      );
      expect(existsSync(join(project, "pocket_drivers/include/pocket_drivers_gen.h"))).toBe(true);
      const autolink = readFileSync(join(project, "autolink.cmake"), "utf8");
      for (const name of ["m5_bsp_papermono", "m5_target_papermono", "m5_papermono_drivers"])
        expect(autolink).toContain(name);
    } finally {
      rmSync(outdir, { recursive: true, force: true });
    }
  });
});
