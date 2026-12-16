import { describe, expect, test } from "bun:test";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "../core/index.ts";
import { parseSifliFlashArgs, stageSifliProject } from "../kits/sifli/index.ts";
import { m5stackStopwatch } from "../targets/m5stack-stopwatch/index.ts";
import {
  sifliSf32lb57MosaicoX,
  sifliSf32lb57MosaicoXBoard,
} from "../targets/sifli-sf32lb57-mosaicox/index.ts";

describe("SiFli composable board target & cross-platform hooks", () => {
  test("sifliSf32lb57MosaicoX implements PocketHostTarget and ComposableHostTarget", () => {
    expect(isHostTarget(sifliSf32lb57MosaicoX)).toBe(true);
    expect(sifliSf32lb57MosaicoX.id).toBe("sifli-sf32lb57-mosaicox");
    expect(sifliSf32lb57MosaicoX.platform).toBe("sifli");
    expect(Object.keys(sifliSf32lb57MosaicoX).sort()).toEqual([
      "build",
      "host",
      "kind",
      "root",
      "title",
    ]);

    const cfg = defineHostConfig({
      host: sifliSf32lb57MosaicoX,
      app: {
        id: "dev.pocket.sifli.test",
        title: "SiFli Test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "sifli-test",
        framework: "solid",
        viewport: { fixed: { logical: [480, 480], presentation: "native" } },
        features: ["input.touch", "input.buttons", "text.glyphs.baked"],
        tickHz: 60,
      },
    });
    expect(cfg.host).toBe(sifliSf32lb57MosaicoX);
  });

  test("composing a module with capabilities + onGuestReady/beforePresent derives host JSON and stages SiFli SCons project", () => {
    const tmp = mkdtempSync(join(tmpdir(), "pocket-targets-sifli-"));
    try {
      const bakeAssets = () => [{ key: "mote:demo", data: new Uint8Array([1, 2, 3]) }];
      const fakeMote = defineNativeModule({
        id: "mote-3d",
        root: tmp,
        capabilities: ["ui.mote"],
        assets: [bakeAssets],
        hooks: {
          headers: ["mote_plugin.h"],
          onGuestReady: "mote_on_guest_ready",
          beforePresent: "mote_before_present",
        },
        sifli: {
          sources: ["mote_plugin.c"],
          includeDirs: ["include"],
          projConf: ["CONFIG_POCKETJS_MOTE=y", "CONFIG_POCKETJS_EPIC_BGR565=y"],
          linkerOrderFile: "sram.ld",
        },
      });

      const composed = sifliSf32lb57MosaicoX.compose({
        modules: [fakeMote],
        projConf: ["CONFIG_POCKETJS_HEAP_KB=4096"],
      });

      // Derived host JSON includes ui.mote without mutating the base file
      expect(composed.host).not.toBe(sifliSf32lb57MosaicoX.host);
      expect((composed as { assets?: readonly unknown[] }).assets).toEqual([bakeAssets]);
      const derivedHost = JSON.parse(readFileSync(composed.host, "utf8")) as {
        id: string;
        capabilities: string[];
      };
      expect(derivedHost.id).toBe("sifli-sf32lb57-mosaicox");
      expect(derivedHost.capabilities).toContain("ui.mote");
      expect(derivedHost.capabilities).toContain("input.touch");

      // Also verify ESP-IDF target merges module capabilities and assets cleanly
      const swComposed = m5stackStopwatch.compose({ modules: [fakeMote] });
      expect((swComposed as { assets?: readonly unknown[] }).assets).toEqual([bakeAssets]);
      const swHost = JSON.parse(readFileSync(swComposed.host, "utf8")) as {
        capabilities: string[];
      };
      expect(swHost.capabilities).toContain("ui.mote");

      // Stage SiFli SCons project
      const staged = stageSifliProject({
        spec: {
          id: "sifli-sf32lb57-mosaicox",
          title: "SiFli SF32LB57 MosaicoX",
          board: "sf32lb57ey_mosaicox_n16r8-qspi",
          chip: "SF32LB57",
          root: sifliSf32lb57MosaicoX.root!,
          host: "pocket.host.json",
          boardSearchPath: "boards",
          hostMain: "host/main.c",
          projConf: ["proj.conf"],
          baseModules: [sifliSf32lb57MosaicoXBoard],
        },
        modules: [sifliSf32lb57MosaicoXBoard, fakeMote],
        extraProjConf: ["CONFIG_POCKETJS_HEAP_KB=4096"],
        outdir: join(tmp, "out"),
      });

      expect(existsSync(join(staged.projectDir, "SConstruct"))).toBe(true);
      expect(existsSync(join(staged.projectDir, "SConscript"))).toBe(true);
      expect(existsSync(join(staged.projectDir, "Kconfig"))).toBe(true);
      expect(existsSync(join(staged.projectDir, "Kconfig.proj"))).toBe(true);
      expect(existsSync(join(staged.projectDir, "src/main.c"))).toBe(true);
      expect(existsSync(join(staged.projectDir, "src/sifli_mosaicox_host.h"))).toBe(true);

      const projConf = readFileSync(join(staged.projectDir, "proj.conf"), "utf8");
      expect(projConf).toContain("CONFIG_POCKETJS_MOTE=y");
      expect(projConf).toContain("CONFIG_POCKETJS_EPIC_BGR565=y");
      expect(projConf).toContain("CONFIG_POCKETJS_HEAP_KB=4096");
      expect(projConf).not.toContain("CONFIG_POCKETJS_HEAP_KB=3840");

      const genC = readFileSync(join(staged.projectDir, "src/pocket_modules_gen.c"), "utf8");
      expect(genC).toContain("mote_on_guest_ready(context, js_ctx);");
      expect(genC).toContain("mote_before_present(context, runtime)");
      expect(genC).toContain("return true;");

      const autolinkPy = readFileSync(join(staged.projectDir, "autolink_scons.py"), "utf8");
      expect(autolinkPy).toContain("mosaico.c");
      expect(autolinkPy).toContain("mote_plugin.c");
      expect(autolinkPy).toContain("sram.ld");
    } finally {
      rmSync(tmp, { recursive: true, force: true });
    }
  });

  test("parseSifliFlashArgs parses port, baud, bootloader, and dry-run flags", () => {
    const parsed = parseSifliFlashArgs([
      "--port",
      "/dev/cu.usbserial-10",
      "-b",
      "1500000",
      "--with-bootloader",
      "--dry-run",
    ]);
    expect(parsed.port).toBe("/dev/cu.usbserial-10");
    expect(parsed.baud).toBe(1500000);
    expect(parsed.withBootloader).toBe(true);
    expect(parsed.dryRun).toBe(true);
  });
});
