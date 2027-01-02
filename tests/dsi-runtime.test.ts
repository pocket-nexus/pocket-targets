import { describe, expect, test } from "bun:test";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { resolvePocketJsRoot } from "../core/pocketjs-source.ts";
import { DSI_BUNDLE_MAGIC, writeBundleSlot } from "../kits/dsi/repack.ts";

const ROOT = resolve(import.meta.dir, "..");
const RUNTIME = resolve(ROOT, "kits/dsi/runtime");
const FIXTURES = resolve(ROOT, "tests/fixtures/dsi");
const cc = process.env.CC ?? "cc";
const MAGIC = new TextEncoder().encode(DSI_BUNDLE_MAGIC);
const hasCompiler = Boolean(Bun.which(cc));

function run(args: string[], cwd = ROOT): { ok: boolean; output: string } {
  const result = Bun.spawnSync(args, { cwd, stdout: "pipe", stderr: "pipe" });
  return { ok: result.exitCode === 0, output: result.stdout.toString() + result.stderr.toString() };
}

function build(args: string[]): void {
  const result = run([cc, ...args]);
  if (!result.ok) throw new Error(`${cc} ${args.join(" ")} failed:\n${result.output}`);
}

function count(haystack: Uint8Array, needle: Uint8Array): number {
  let found = 0;
  outer: for (let i = 0; i + needle.length <= haystack.length; i++) {
    for (let j = 0; j < needle.length; j++) if (haystack[i + j] !== needle[j]) continue outer;
    found++;
  }
  return found;
}

/** Runs `body` with a fresh directory, removed afterwards even when the body throws. */
async function inWorkDir<T>(body: (dir: string) => T | Promise<T>): Promise<T> {
  const dir = mkdtempSync(join(tmpdir(), "pocket-targets-dsi-"));
  try {
    return await body(dir);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

describe("the DSi runtime on the host", () => {
  test.skipIf(!hasCompiler)("the portable units pass: present, the CPU display, keys, touch, package source and the empty slot", async () => {
    const pocketjs = await resolvePocketJsRoot({ platform: "nintendo-dsi", projectDir: ROOT });
    const contracts = join(pocketjs, "contracts/generated");
    await inWorkDir(dir => {
      const binary = join(dir, "units");
      build([
        "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", contracts, "-I", RUNTIME,
        join(FIXTURES, "units.c"),
        join(RUNTIME, "present.c"), join(RUNTIME, "display.c"), join(RUNTIME, "input_source.c"),
        join(RUNTIME, "bundle.c"), join(RUNTIME, "package_source.c"),
        "-o", binary,
      ]);
      expect(run([binary]).output).toContain("dsi units passed");
    });
  }, 120_000);

  test.skipIf(!hasCompiler)("the slot's magic is in the image once at every optimization level", async () => {
    await inWorkDir(dir => {
      for (const opt of ["-O0", "-Os", "-O3"]) {
        const object = join(dir, `bundle${opt}.o`);
        build(["-std=c11", "-Wall", "-Wextra", "-Werror", opt, "-I", RUNTIME, "-c", join(RUNTIME, "bundle.c"), "-o", object]);
        // The code compares the magic one character at a time, so a second copy is a repack error.
        expect(count(new Uint8Array(readFileSync(object)), MAGIC), opt).toBe(1);
      }
    });
  }, 120_000);

  test.skipIf(!hasCompiler)("a bundle repacked into the slot is the bundle the device code reads, at every optimization level", async () => {
    await inWorkDir(dir => {
      const bundle = Uint8Array.from({ length: 4096 }, (_, index) => (index * 7 + 3) & 0xff);
      const expected = join(dir, "bundle.pkb");
      writeFileSync(expected, bundle);
      for (const opt of ["-O0", "-O3"]) {
        const object = join(dir, `bundle${opt}.o`);
        build(["-std=c11", "-Wall", "-Wextra", "-Werror", opt, "-I", RUNTIME, "-c", join(RUNTIME, "bundle.c"), "-o", object]);
        build(["-std=c11", "-Wall", "-Wextra", "-Werror", opt, "-I", RUNTIME, join(FIXTURES, "slot.c"), object, "-o", join(dir, `empty${opt}`)]);
        expect(run([join(dir, `empty${opt}`), "--empty"]).ok, `${opt} empty`).toBe(true);
        const patched = writeBundleSlot(new Uint8Array(readFileSync(object)), bundle);
        writeFileSync(join(dir, `patched${opt}.o`), patched);
        build(["-std=c11", "-Wall", "-Wextra", "-Werror", opt, "-I", RUNTIME, join(FIXTURES, "slot.c"), join(dir, `patched${opt}.o`), "-o", join(dir, `patched${opt}`)]);
        expect(run([join(dir, `patched${opt}`), "--expect", expected]).ok, `${opt} patched`).toBe(true);
      }
    });
  }, 240_000);
});

describe("the slot's layout is one contract", () => {
  test("kits/dsi/runtime/bundle.h and kits/dsi/repack.ts name the same magic, capacity and header size", () => {
    const header = readFileSync(join(RUNTIME, "bundle.h"), "utf8");
    const define = (name: string) => header.match(new RegExp(`#define ${name}\\s+(.+)`))?.[1]?.trim();
    expect(define("POCKET_DSI_BUNDLE_MAGIC")).toBe(`"${DSI_BUNDLE_MAGIC}"`);
    expect(define("POCKET_DSI_BUNDLE_CAPACITY")).toBe("(512u * 1024u)");
    expect(define("POCKET_DSI_BUNDLE_HEADER_BYTES")).toBe("16u");
  });

  test("the bundle slot's C struct places the bytes after the 16-byte header", () => {
    const source = readFileSync(join(RUNTIME, "bundle.c"), "utf8");
    expect(source).toContain("char magic[8];");
    expect(source).toContain("uint32_t capacity;");
    expect(source).toContain("uint32_t length;");
    expect(source).toContain("uint8_t bytes[POCKET_DSI_BUNDLE_CAPACITY];");
  });
});
