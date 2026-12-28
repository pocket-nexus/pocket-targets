import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { stageSifliProject } from "../kits/sifli/index.ts";
import { playTrack, stopTrack } from "../targets/sifli-sf32lb57-epd-gyd7n6/speaker.ts";
import {
  milliseconds, refreshPanel, setFrontlight,
} from "../targets/sifli-sf32lb57-epd-gyd7n6/controls.ts";
import {
  SIFLI_SF32LB57_EPD_GYD7N6_BOARD,
  sifliSf32lb57EpdGyd7n6,
  sifliSf32lb57EpdGyd7n6Controls,
  sifliSf32lb57EpdGyd7n6Host,
  sifliSf32lb57EpdGyd7n6Speaker,
} from "../targets/sifli-sf32lb57-epd-gyd7n6/index.ts";

const root = resolve(import.meta.dir, "..");
const board = join(root, "targets/sifli-sf32lb57-epd-gyd7n6");
const panel = join(board, "peripherals/epd_e0470a03");
const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");

// The C programs assert; a failed check exits non-zero and prints the condition.
describe.skipIf(!cc)("SF32LB57 e-paper C code on the host", () => {
  const dir = mkdtempSync(join(tmpdir(), "pocket-targets-epd-"));
  const stream = join(dir, "stream");
  const tone = join(dir, "tone");
  const hold = join(dir, "hold");
  const page = join(dir, "page");
  const blit = join(dir, "blit");

  const compile = (args: string[], out: string) => {
    const run = Bun.spawnSync(
      [cc!, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", ...args, "-lm", "-o", out],
      { stderr: "pipe" },
    );
    expect(run.success, run.stderr.toString()).toBe(true);
  };

  beforeAll(() => {
    compile(
      [
        "-DEPD_STREAM_TEST", "-I", panel,
        join(panel, "epd_stream.c"), join(root, "tests/sifli-epd-stream.c"),
      ],
      stream,
    );
    compile(
      [
        "-DEPD_TONE_TEST", "-I", join(board, "host"),
        join(board, "host/epd_tone.c"), join(root, "tests/sifli-epd-tone.c"),
      ],
      tone,
    );
    compile(
      [
        "-DEPD_HOLD_TEST", "-DEPD_STREAM_TEST", "-I", join(board, "host"), "-I", panel,
        join(board, "host/epd_hold.c"), join(panel, "epd_stream.c"),
        join(root, "tests/sifli-epd-hold.c"),
      ],
      hold,
    );
    compile(
      [
        "-DEPD_TONE_TEST", "-I", join(board, "host"),
        join(board, "host/epd_page.c"), join(board, "host/epd_tone.c"),
        join(root, "tests/sifli-epd-page.c"),
      ],
      page,
    );
    compile(
      [
        "-DEPD_BLIT_TEST", "-I", join(board, "host"),
        join(board, "host/epd_blit.c"), join(root, "tests/sifli-epd-blit.c"),
      ],
      blit,
    );
  });
  afterAll(() => rmSync(dir, { recursive: true, force: true }));

  test.each([
    ["plain", "random writes while the panel scans"],
    ["calm", "scans end and begin again between writes"],
    ["preempted", "frames start in the middle of a block"],
    ["delayed", "drives that start some frames after the write"],
    ["starved", "the retire thread is late"],
    ["failing", "failed frames are repeated"],
    ["budget", "few blocks are retired in each frame"],
    ["cold", "the long drives of a cold panel"],
    ["overload", "every hazard at once"],
    ["idle", "tags are retired after the scan has stopped"],
    ["gray", "still blocks converge to their gray"],
    ["gray-hostile", "convergence with writes and failed frames in it"],
    ["aborted", "a scan that stops in a frame repeats it"],
  ])("streaming core, %s: %s", (scenario) => {
    const run = Bun.spawnSync([stream, scenario], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("a moving shape keeps its color on its way and where it turns around", () => {
    const run = Bun.spawnSync([hold], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("content that moves is what the application would draw at its new place", () => {
    const run = Bun.spawnSync([page], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("tone mapping equals its rules for every gray, class and mask position", () => {
    const run = Bun.spawnSync([tone], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("image rows the 2D engine draws are the bytes the rasterizer writes", () => {
    const run = Bun.spawnSync([blit], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });
});

describe("SF32LB57 e-paper target", () => {
  test("is a composable host target for its panel", () => {
    expect(isHostTarget(sifliSf32lb57EpdGyd7n6)).toBe(true);
    expect(sifliSf32lb57EpdGyd7n6.id).toBe("sifli-sf32lb57-epd-gyd7n6");
    expect(Object.keys(sifliSf32lb57EpdGyd7n6).sort()).toEqual([
      "build", "host", "kind", "root", "title",
    ]);
    const config = defineHostConfig({
      host: sifliSf32lb57EpdGyd7n6,
      app: {
        id: "dev.pocket.epaper.test",
        title: "E-paper Test",
        version: "0.1.0",
        entry: "main.tsx",
        output: "epaper-test",
        framework: "solid",
        viewport: { fixed: { logical: [342, 608], presentation: "native" } },
        features: ["input.touch", "input.buttons", "text.glyphs.baked"],
        tickHz: 60,
      },
    });
    expect(config.host).toBe(sifliSf32lb57EpdGyd7n6);
  });

  test("its logical viewport at its raster density is the panel", () => {
    const host = JSON.parse(readFileSync(join(board, "pocket.host.json"), "utf8"));
    expect(host.capabilities).toContain("display.grayscale");
    const [width, height] = host.display.logicalViewports[0];
    const density = host.display.rasterDensity;
    expect([width * density, height * density]).toEqual(host.panel.primary);
  });

  test("its controls are an optional module", () => {
    const composed = sifliSf32lb57EpdGyd7n6.compose({ modules: [sifliSf32lb57EpdGyd7n6Controls] });
    const ids = (target: typeof composed) => target.modules.map((module) => module.id);
    expect(ids(composed)).toContain("sifli-sf32lb57-epd-gyd7n6-controls");
    expect(ids(sifliSf32lb57EpdGyd7n6)).not.toContain("sifli-sf32lb57-epd-gyd7n6-controls");
  });

  test("the control functions check their range and do nothing on other hosts", () => {
    const host = globalThis as { epaper?: unknown };
    expect(setFrontlight(50)).toBe(false);
    expect(milliseconds()).toBeUndefined();
    expect(() => refreshPanel()).not.toThrow();
    const calls: unknown[] = [];
    host.epaper = {
      frontlight: (percent: number, tone: number) => { calls.push([percent, tone]); return true; },
      refresh: () => { calls.push("refresh"); },
      milliseconds: () => 1234,
    };
    try {
      expect(setFrontlight(140.4, "warm")).toBe(true);
      expect(setFrontlight(-3, "cool")).toBe(true);
      setFrontlight(49.6);
      refreshPanel();
      expect(milliseconds()).toBe(1234);
      expect(calls).toEqual([[100, 2], [0, 1], [50, 0], "refresh"]);
    } finally {
      delete host.epaper;
    }
  });

  test("the speaker is an optional module that turns on the SDK's audio", () => {
    const id = "sifli-sf32lb57-epd-gyd7n6-speaker";
    const composed = sifliSf32lb57EpdGyd7n6.compose({ modules: [sifliSf32lb57EpdGyd7n6Speaker] });
    const module = composed.modules.find((entry) => entry.id === id);
    expect(module?.sifli?.projConf).toContain("CONFIG_AUDIO=y");
    expect(sifliSf32lb57EpdGyd7n6.modules.some((entry) => entry.id === id)).toBe(false);
  });

  test("the speaker functions keep to their range and do nothing on other hosts", () => {
    const host = globalThis as { epaperSpeaker?: unknown };
    expect(playTrack(1000)).toBe(false);
    expect(() => stopTrack()).not.toThrow();
    const calls: unknown[] = [];
    host.epaperSpeaker = {
      play: (at: number, volume: number) => { calls.push([at, volume]); return true; },
      stop: () => { calls.push("stop"); },
    };
    try {
      expect(playTrack(1000.4)).toBe(true);
      playTrack(-5, 99);
      stopTrack();
      expect(calls).toEqual([[1000, 10], [0, 15], "stop"]);
    } finally {
      delete host.epaperSpeaker;
    }
  });
});
