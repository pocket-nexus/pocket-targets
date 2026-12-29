import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { copyFileSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { defineHostConfig, isHostTarget } from "@pocketjs/framework/host-config";
import { stageSifliProject } from "../kits/sifli/index.ts";
import { playTrack, stopTrack } from "../targets/sifli-sf32lb57-epd-gyd7n6/speaker.ts";
import {
  milliseconds, refreshPanel, setFrontlight, setScrollInterval, setVcom,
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
const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");

// The C programs assert; a failed check exits non-zero and prints the condition.
describe.skipIf(!cc)("SF32LB57 e-paper C code on the host", () => {
  const dir = mkdtempSync(join(tmpdir(), "pocket-targets-epd-"));
  const tone = join(dir, "tone");
  const page = join(dir, "page");
  const transition = join(dir, "transition");
  const stream = join(dir, "stream");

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
        "-DEPD_TONE_TEST", "-I", join(board, "host"),
        join(board, "host/epd_tone.c"), join(root, "tests/sifli-epd-tone.c"),
      ],
      tone,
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
        "-I", join(board, "host"), "-I", join(board, "peripherals/epd_e0470a03"),
        join(board, "host/epd_page.c"), join(root, "tests/sifli-epd-transition.c"),
      ],
      transition,
    );
    // Compile the actual writer and retire loop with a single-threaded test port.
    const peripheral = join(board, "peripherals/epd_e0470a03");
    copyFileSync(join(peripheral, "epd_stream.c"), join(dir, "epd_stream.c"));
    copyFileSync(join(root, "tests/sifli-epd-stream-port.h"), join(dir, "epd_stream_port.h"));
    compile(
      ["-I", peripheral, join(dir, "epd_stream.c"), join(root, "tests/sifli-epd-stream.c")],
      stream,
    );
  });
  afterAll(() => rmSync(dir, { recursive: true, force: true }));

  test("content that moves is what the application would draw at its new place", () => {
    const run = Bun.spawnSync([page], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("tone mapping equals its rules for every gray, class and mask position", () => {
    const run = Bun.spawnSync([tone], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("scrolling clears departing glyphs and protects solid shapes across strips", () => {
    const run = Bun.spawnSync([transition], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stdout.toString() + run.stderr.toString()).toBe(0);
  });

  test("scrolling eases strokes into black, preserves overlaps and retires mixed tags", () => {
    const run = Bun.spawnSync([stream], { stdout: "pipe", stderr: "pipe" });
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

  test("setting VCOM rounds to the supply's steps and reports a refused value", () => {
    const host = globalThis as { epaper?: unknown };
    expect(setVcom(2100)).toBe(false);
    const calls: number[] = [];
    host.epaper = { vcom: (mv: number) => { calls.push(mv); return mv >= 1200 && mv <= 2800; } };
    try {
      expect(setVcom(2100)).toBe(true);
      expect(setVcom(1984.6)).toBe(true);
      // Never clamped: a sign error must not turn into another voltage.
      expect(setVcom(-2100)).toBe(false);
      expect(setVcom(2810)).toBe(false);
      expect(calls).toEqual([2100, 1980, -2100, 2810]);
    } finally {
      delete host.epaper;
    }
  });

  test("scroll pacing and lighter text are opt-in and reset when the list closes", () => {
    const host = globalThis as { epaper?: unknown };
    const calls: [number, boolean][] = [];
    expect(() => setScrollInterval(33)).not.toThrow();
    host.epaper = {};
    try {
      expect(() => setScrollInterval(33)).not.toThrow();
      host.epaper = { scrollInterval: (ms: number, light: boolean) => calls.push([ms, light]) };
      setScrollInterval(1001);
      setScrollInterval(-1);
      setScrollInterval(1000 / 30);
      setScrollInterval(33, { lightText: true });
      setScrollInterval(0);
      expect(calls).toEqual([[1000, false], [0, false], [33, false], [33, true], [0, false]]);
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
