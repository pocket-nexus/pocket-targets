import { describe, expect, test } from "bun:test";
import { existsSync, readFileSync } from "node:fs";
import { resolve } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "../core/index.ts";
import { assertComposable, containerEngine, createDsiTarget, moduleInputs } from "../kits/dsi/index.ts";
import { generateAutolinkArtifacts } from "../core/codegen.ts";
import { nintendoDsi } from "../targets/nintendo-dsi/index.ts";

const ROOT = resolve(import.meta.dir, "..");
const HOST = JSON.parse(readFileSync(resolve(ROOT, "targets/nintendo-dsi/pocket.host.json"), "utf8"));

describe("the Nintendo DSi target", () => {
  test("is a host target that builds a generic runtime", () => {
    expect(isHostTarget(nintendoDsi)).toBe(true);
    expect(nintendoDsi.id).toBe("nintendo-dsi");
    expect(nintendoDsi.platform).toBe("nintendo-dsi");
    expect(nintendoDsi.build?.genericRuntime?.extension).toBe(".nds");
    expect(nintendoDsi.build?.genericRuntime?.repack).toBeFunction();
    expect(nintendoDsi.build?.artifact).toBe("{outdir}/runtime");
    expect(nintendoDsi.host).toBe(resolve(ROOT, "targets/nintendo-dsi/pocket.host.json"));
  });

  test("its host contract is the DSi's two screens, 256 by 192 each, and the host's input", () => {
    expect(HOST.id).toBe(nintendoDsi.id);
    expect(HOST.format).toBe("pocket-host/2");
    expect(HOST.form).toBe("takeover");
    expect(HOST.display.logicalViewports).toEqual([[256, 192]]);
    expect(HOST.display.auxiliary.logicalViewports).toEqual([[256, 192]]);
    expect(HOST.panel).toEqual({ primary: [256, 192], auxiliary: [256, 192] });
    expect(HOST.capabilities).toContain("display.auxiliary");
    expect(HOST.capabilities).toContain("input.buttons");
    expect(HOST.capabilities.some((name: string) => name.startsWith("input.axis"))).toBe(false);
  });

  test("the kit imports the framework only as types at top level: it is an optional peer", () => {
    for (const file of ["kits/dsi/adapter.ts", "kits/dsi/repack.ts", "kits/dsi/native.ts", "targets/nintendo-dsi/index.ts"]) {
      const source = readFileSync(resolve(ROOT, file), "utf8");
      const valueImports = source.split("\n").filter(line => /^import /.test(line) && !/^import type /.test(line) && line.includes("@pocketjs/framework"));
      expect(valueImports, file).toEqual([]);
    }
  });

  test("every source input the build declares is a file in this repository", () => {
    const sources = nintendoDsi.build?.sourceInputs;
    expect(Array.isArray(sources)).toBe(true);
    const files = sources as string[];
    expect(files.length).toBeGreaterThan(0);
    for (const path of files) expect(existsSync(path), path).toBe(true);
    for (const name of ["present.c", "display.c", "bundle.c", "input_source.c", "guest.c"]) {
      expect(files).toContain(resolve(ROOT, "kits/dsi/runtime", name));
    }
    expect(files).toContain(resolve(ROOT, "kits/dsi/rom/Makefile"));
    expect(files).toContain(resolve(ROOT, "targets/nintendo-dsi/host/main.c"));
  });

  test("the example app's features are the host's capabilities", () => {
    const config = readFileSync(resolve(ROOT, "examples/nintendo-dsi-hello/pocket.host.config.ts"), "utf8");
    const features = config.match(/features:\s*\[([^\]]*)\]/)?.[1]?.match(/"([^"]+)"/g)?.map(name => name.slice(1, -1)) ?? [];
    expect(features.length).toBeGreaterThan(0);
    for (const feature of features) expect(HOST.capabilities, feature).toContain(feature);
  });

  test("the target's enumerable keys are the host contract's, so defineHostConfig accepts it", () => {
    expect(Object.keys(nintendoDsi).sort()).toEqual(["build", "host", "kind", "root", "title"]);
    expect(() => defineHostConfig({ host: nintendoDsi })).not.toThrow();
  });

  test("compose adds native modules: their dsi sources join the build inputs, and the target keeps its recipe", () => {
    const natives = defineNativeModule({
      id: "test-natives",
      root: ROOT,
      dsi: { sources: ["tests/fixtures/dsi/units.c"], includeDirs: ["tests/fixtures/dsi"] },
    });
    const composed = nintendoDsi.compose({ modules: [natives] });
    expect(composed.id).toBe("nintendo-dsi");
    expect(composed.build?.genericRuntime?.extension).toBe(".nds");
    expect(composed.build?.sourceInputs as string[]).toContain(resolve(ROOT, "tests/fixtures/dsi/units.c"));
    // The target the ROM is built from is not changed by composing another.
    expect(nintendoDsi.build?.sourceInputs as string[]).not.toContain(resolve(ROOT, "tests/fixtures/dsi/units.c"));
  });

  test("createDsiTarget makes a target for another id with the same recipe", () => {
    const other = createDsiTarget({ id: "nintendo-dsi-test", title: "DSi test", root: ROOT, host: "targets/nintendo-dsi/pocket.host.json" });
    expect(other.id).toBe("nintendo-dsi-test");
    expect(other.build?.genericRuntime?.extension).toBe(".nds");
  });
});

describe("composing native modules", () => {
  const hooks = (hooks: Record<string, string>) => defineNativeModule({ id: "hooked", root: ROOT, hooks });

  test("the DSi loop's hooks are accepted; the others are refused by name", () => {
    expect(() => assertComposable([hooks({ init: "a", onGuestReady: "b", beforeFrame: "c", afterFrame: "d" })])).not.toThrow();
    for (const name of ["buttons", "beforePresent", "onAppStart", "onRequest"]) {
      expect(() => assertComposable([hooks({ [name]: "x" })]), name).toThrow(name);
    }
  });

  test("modules that provide pak assets are refused", () => {
    const assets = defineNativeModule({ id: "baker", root: ROOT, assets: [() => []] });
    expect(() => assertComposable([assets])).toThrow("pak assets");
  });

  test("a module's sources, includes and flags appear once however many modules name them", () => {
    const shared = { sources: ["tests/fixtures/dsi/units.c"], includeDirs: ["tests/fixtures/dsi"], cflags: ["-DX=1"] };
    const a = defineNativeModule({ id: "a", root: ROOT, dsi: shared });
    const b = defineNativeModule({ id: "b", root: ROOT, dsi: shared });
    const inputs = moduleInputs([a, b]);
    expect(inputs.sources).toEqual([resolve(ROOT, "tests/fixtures/dsi/units.c")]);
    expect(inputs.includes).toEqual([resolve(ROOT, "tests/fixtures/dsi")]);
    expect(inputs.cflags).toEqual(["-DX=1"]);
  });

  test("the dsi platform emits the dispatcher, and not the Cargo manifest", () => {
    const files = generateAutolinkArtifacts([hooks({ init: "a" })], "dsi");
    expect([...files.keys()].sort()).toEqual(["pocket_modules_gen.c", "pocket_modules_gen.h"]);
    expect(files.get("pocket_modules_gen.c")).toContain("pocket_modules_init");
  });

  test("the container engine is Docker unless POCKETJS_CONTAINER names another", () => {
    expect(containerEngine({})).toBe("docker");
    expect(containerEngine({ POCKETJS_CONTAINER: "podman" })).toBe("podman");
  });
});
