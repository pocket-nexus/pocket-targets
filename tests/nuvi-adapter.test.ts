import { afterEach, beforeEach, describe, expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { deployNuviBuild, detectNuviMounts, parseNuviDeployArgs, renderNuviFields, stageNuviProject } from "../kits/nuvi/index.ts";
import { garminNuvi250 } from "../targets/garmin-nuvi250/index.ts";

const PROGRAM = resolve(import.meta.dir, "../targets/garmin-nuvi250/host");
const MODEL = { hasModel: true, hasRequests: true, deviceFields: ["gps_fix", "requests"], assignableFields: ["gps_fix"] };

let dir: string;
beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), "pocket-targets-nuvi-"));
});
afterEach(() => {
  rmSync(dir, { recursive: true, force: true });
});

describe("nüvi 250 target", () => {
  test("is a PocketHostTarget that hosts an AOT application", () => {
    expect(isHostTarget(garminNuvi250)).toBe(true);
    expect(Object.keys(garminNuvi250).sort()).toEqual(["build", "host", "kind", "root", "title"]);
    expect(garminNuvi250.id).toBe("garmin-nuvi250");
    expect(JSON.parse(readFileSync(garminNuvi250.host, "utf8")).id).toBe(garminNuvi250.id);
    expect(garminNuvi250.build.input).toBe("aot");
    const config = defineHostConfig({
      host: garminNuvi250,
      app: {
        id: "dev.pocket.nuvi.test",
        title: "nuvi test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "nuvi-test",
        framework: "solid",
        viewport: { fixed: { logical: [320, 240], presentation: "native" } },
        features: ["input.touch", "text.glyphs.baked"],
        tickHz: 30,
        aot: true,
        model: "compiled",
      },
    });
    expect(config.host).toBe(garminNuvi250);
  });

  test("host.c fills as many values as the target names fields", () => {
    const index = readFileSync(resolve(PROGRAM, "../index.ts"), "utf8");
    const names = [...index.slice(index.indexOf("fields: [")).matchAll(/"[a-z]+_([a-z]+)"/g)].map((match) => match[1]!.toUpperCase());
    const values = /enum \{ (.*), FIELDS \}/.exec(readFileSync(join(PROGRAM, "host.c"), "utf8"))![1]!.split(", ");
    expect(names).toEqual(values);
  });
});

describe("nüvi project staging", () => {
  test("fills only the fields that device.ts declares, by their place in host.c", () => {
    const source = renderNuviFields(["clock_hour", "gps_fix"], MODEL);
    expect(source).toContain("const FIELDS: usize = 2;");
    expect(source).toContain("Field::set(model.device_gps_fix_mut(), values[1])");
    expect(source).not.toContain("clock_hour");
  });

  test("refuses an application that cannot close, and a field of another type", () => {
    expect(() => renderNuviFields(["gps_fix"], { ...MODEL, hasRequests: false })).toThrow("cannot close");
    expect(() => renderNuviFields(["gps_fix"], { ...MODEL, hasModel: false })).toThrow("cannot close");
    expect(() => renderNuviFields(["gps_fix"], { ...MODEL, assignableFields: [] })).toThrow("gps_fix must be a number");
  });

  test("names the PocketJS crates and leaves the sources in the package", () => {
    const aotDir = join(dir, "aot");
    mkdirSync(aotDir);
    writeFileSync(
      join(aotDir, "app_model.rs"),
      "pub struct AppModel {}\nimpl AppModel {\n  pub fn device_gps_fix_mut(&mut self) -> &mut bool { unimplemented!() }\n  pub fn device_requests_mut(&mut self) -> &mut Vec<String> { unimplemented!() }\n}\n",
    );
    const project = stageNuviProject({ outdir: dir, pocketjsRoot: "/opt/pocketjs", program: PROGRAM, fields: ["gps_fix"], aotDir });
    const manifest = readFileSync(join(project, "Cargo.toml"), "utf8");
    expect(manifest).toContain("/opt/pocketjs/engine/microts-runtime");
    expect(manifest).toContain(join(PROGRAM, "src/lib.rs"));
    expect(manifest).not.toContain("third_party");
    expect(existsSync(join(project, "src"))).toBe(false);
    expect(readFileSync(join(project, "fields.rs"), "utf8")).toContain("device_gps_fix_mut");
  });
});

describe("nüvi deploy", () => {
  const context = (...args: string[]) => ({ args, outdir: join(dir, "out"), output: "hello" });
  beforeEach(() => {
    mkdirSync(join(dir, "out/application"), { recursive: true });
    writeFileSync(join(dir, "out/application/hello.bin"), "program");
    mkdirSync(join(dir, "media/stick"), { recursive: true });
    mkdirSync(join(dir, "media/nuvi/Garmin"), { recursive: true });
  });

  test("parses its options and refuses others", () => {
    expect(parseNuviDeployArgs(["-m", "/mnt/nuvi", "--dry-run"])).toEqual({ mount: "/mnt/nuvi", dryRun: true });
    expect(parseNuviDeployArgs(["--mount=/mnt/nuvi"])).toEqual({ mount: "/mnt/nuvi", dryRun: false });
    expect(() => parseNuviDeployArgs(["--mount"])).toThrow("requires the storage root");
    expect(() => parseNuviDeployArgs(["--port", "x"])).toThrow("unknown nuvi deploy option");
  });

  test("copies the program to the only Garmin volume", () => {
    const parents = [join(dir, "media"), join(dir, "missing")];
    expect(detectNuviMounts(parents)).toEqual([join(dir, "media/nuvi")]);
    deployNuviBuild(context("--dry-run"), parents);
    expect(existsSync(join(dir, "media/nuvi/Garmin/Apps"))).toBe(false);
    deployNuviBuild(context(), parents);
    expect(readFileSync(join(dir, "media/nuvi/Garmin/Apps/hello.bin"), "utf8")).toBe("program");
  });

  test("does not guess between volumes and does not write to another device", () => {
    mkdirSync(join(dir, "media/card/Garmin"), { recursive: true });
    expect(() => deployNuviBuild(context(), [join(dir, "media")])).toThrow("more than one");
    expect(() => deployNuviBuild(context(), [])).toThrow("no nüvi storage");
    expect(() => deployNuviBuild(context("--mount", join(dir, "media/stick")))).toThrow("no Garmin directory");
    expect(existsSync(join(dir, "media/stick/Garmin"))).toBe(false);
  });
});
