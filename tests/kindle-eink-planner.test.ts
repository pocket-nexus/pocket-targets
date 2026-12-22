import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "..");
const runtime = join(root, "kits/kindle/runtime");
const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");

// The scenarios assert inside tests/kindle-eink-planner.c; a failed check exits
// non-zero and prints the simulated time and the condition.
describe.skipIf(!cc)("Kindle E-Ink refresh planner on a simulated panel", () => {
  const dir = mkdtempSync(join(tmpdir(), "pocket-targets-eink-"));
  const bin = join(dir, "kindle-eink-planner");

  beforeAll(() => {
    const compile = Bun.spawnSync(
      [
        cc!, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
        "-I", join(runtime, "include"), "-I", join(runtime, "src"),
        join(runtime, "src/eink_planner.c"), join(root, "tests/kindle-eink-planner.c"),
        "-o", bin,
      ],
      { stderr: "pipe" },
    );
    expect(compile.success, compile.stderr.toString()).toBe(true);
  });
  afterAll(() => rmSync(dir, { recursive: true, force: true }));

  test.each([
    ["stroke", "a diagonal over gray content drives only the pixels it draws"],
    ["erase", "erasing cleans the ghosted tiles without a full-screen refresh"],
    ["pages", "a page change is one FULL update and every sixth flashes"],
    ["navigate", "a page opened by a tap is drawn once, not as a motion preview"],
    ["button", "small changes use DU or GL16 and are cleaned after they rest"],
    ["animation", "flipping pixels use A2, never queue, and are cleaned while moving"],
    ["life", "slow gray animation keeps its grays"],
    ["neighbor", "ghosting beside moving content is cleaned"],
    ["random", "random drawing converges on the wanted image without ghosting"],
    ["faults", "lost markers and failed sends recover"],
    ["modes", "fixed waveforms, dark mode and swipes"],
  ])("%s: %s", (scenario) => {
    const run = Bun.spawnSync([bin, scenario], { stdout: "pipe", stderr: "pipe" });
    expect(run.exitCode, run.stderr.toString()).toBe(0);
  });
});
