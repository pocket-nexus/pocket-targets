import { afterEach, describe, expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { parsePocketProfile } from "@pocketjs/framework/profile";
import {
  POCKET_BINDING_GENERATION,
  prepareRuntimeRelease,
  writeRuntimeManifest,
} from "@pocketjs/framework/runtime-release";
import {
  M5STACK_TAB5_APP_PARTITION_OFFSET,
  M5STACK_TAB5_APP_PARTITION_SIZE,
  M5STACK_TAB5_FLASH_SIZE,
} from "../targets/m5stack-tab5/index.ts";
import { decodePartitionSlot } from "../kit/esp32/partition-slot.ts";
import { FLASH_LAYOUT_FILE, type Esp32FlashLayout } from "../kit/esp32/repack.ts";

const root = resolve(import.meta.dir, "..");
const frameworkRoot = process.env.POCKETJS_FRAMEWORK_ROOT
  ? resolve(process.env.POCKETJS_FRAMEWORK_ROOT)
  : resolve(root, "node_modules/@pocketjs/framework");
const pocketCli = join(frameworkRoot, "tools/cli/bin.mjs");
const tab5Example = join(root, "examples/tab5-hello");
const tab5ProfileJson = JSON.parse(
  readFileSync(join(root, "targets/m5stack-tab5/pocket.host.json"), "utf8"),
);
const tab5Profile = parsePocketProfile(tab5ProfileJson);

const temporary: string[] = [];
afterEach(() => {
  for (const dir of temporary.splice(0)) rmSync(dir, { recursive: true, force: true });
});

function runPocket(cwd: string, args: string[], env: Record<string, string> = {}) {
  return Bun.spawnSync({
    cmd: [process.execPath, pocketCli, ...args],
    cwd,
    env: { ...process.env, POCKET_TARGET: "", POCKETJS_FRAMEWORK_ROOT: frameworkRoot, ...env },
    stdout: "pipe",
    stderr: "pipe",
  });
}

async function runPocketAsync(cwd: string, args: string[], env: Record<string, string> = {}) {
  const proc = Bun.spawn({
    cmd: [process.execPath, pocketCli, ...args],
    cwd,
    env: { ...process.env, POCKET_TARGET: "", POCKETJS_FRAMEWORK_ROOT: frameworkRoot, ...env },
    stdout: "pipe",
    stderr: "pipe",
  });
  const [exitCode, stdout, stderr] = await Promise.all([
    proc.exited,
    new Response(proc.stdout).text(),
    new Response(proc.stderr).text(),
  ]);
  return { exitCode, stdout, stderr };
}

async function createTab5RuntimeFixture(runtimeDir: string): Promise<void> {
  mkdirSync(runtimeDir, { recursive: true });
  const bootloader = new Uint8Array([0xe9, 0x04, 0x02, 0x20, 0xde, 0xad, 0xbe, 0xef]);
  const partTable = new Uint8Array([0xaa, 0x50, 0x01, 0x02, 0x00, 0x90, 0x00, 0x00]);
  const factoryApp = new Uint8Array([0xe9, 0x07, 0x02, 0x20, 0x54, 0x41, 0x42, 0x35]);
  writeFileSync(join(runtimeDir, "bootloader.bin"), bootloader);
  writeFileSync(join(runtimeDir, "partition-table.bin"), partTable);
  writeFileSync(join(runtimeDir, "pocketjs_board_m5stack_tab5.bin"), factoryApp);

  const layout: Esp32FlashLayout = {
    schema: "pocket-esp32-flash-layout/1",
    chip: "esp32p4",
    flashSizeBytes: M5STACK_TAB5_FLASH_SIZE,
    flashMode: "dio",
    flashFreq: "80m",
    appPartition: {
      name: "pocket_app",
      offset: M5STACK_TAB5_APP_PARTITION_OFFSET,
      size: M5STACK_TAB5_APP_PARTITION_SIZE,
    },
    segments: [
      { offset: 0x2000, file: "bootloader.bin" },
      { offset: 0x8000, file: "partition-table.bin" },
      { offset: 0x10000, file: "pocketjs_board_m5stack_tab5.bin" },
    ],
  };
  writeFileSync(join(runtimeDir, FLASH_LAYOUT_FILE), JSON.stringify(layout, null, 2) + "\n");
  await writeRuntimeManifest(runtimeDir, {
    target: tab5Profile.id,
    hostAbi: POCKET_BINDING_GENERATION,
    profile: tab5Profile,
    files: [
      "bootloader.bin",
      "partition-table.bin",
      "pocketjs_board_m5stack_tab5.bin",
      FLASH_LAYOUT_FILE,
    ],
    pocketjs: "v0.17.0",
  });
}

describe("M5Stack Tab5 end-to-end pocket CLI workflow", () => {
  test("check, compile, pack (local + HTTP pocket-runtime-release/1) and deploy dry-run work via pocket CLI", async () => {
    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-tab5-e2e-"));
    temporary.push(dir);
    const runtimeDir = join(dir, "runtime");
    await createTab5RuntimeFixture(runtimeDir);

    // 1. `pocket show --json` resolves m5stack-tab5 from examples/tab5-hello/pocket.host.config.ts
    const show = runPocket(tab5Example, ["show", "--json"]);
    expect(show.exitCode, show.stderr.toString()).toBe(0);
    const showReport = JSON.parse(show.stdout.toString());
    expect(showReport.selection.id).toBe("m5stack-tab5");

    // 2. `pocket +m5stack-tab5 check` validates Solid TSX + viewport + capabilities
    const check = runPocket(tab5Example, ["+m5stack-tab5", "check"]);
    expect(check.exitCode, check.stderr.toString() + check.stdout.toString()).toBe(0);

    // 3. `pocket +m5stack-tab5 pack --runtime <dir> --out <merged.bin>`
    //    auto-compiles examples/tab5-hello and writes a merged ESP32-P4 image from 0x0
    const mergedOut = join(dir, "tab5-hello.bin");
    const pack = runPocket(tab5Example, [
      "+m5stack-tab5", "pack",
      "--runtime", runtimeDir,
      "--out", mergedOut,
    ]);
    expect(pack.exitCode, pack.stderr.toString() + pack.stdout.toString()).toBe(0);
    expect(existsSync(mergedOut)).toBe(true);

    const merged = new Uint8Array(readFileSync(mergedOut));
    // Bootloader at 0x2000, partition table at 0x8000, factory runtime at 0x10000
    expect([...merged.subarray(0x2000, 0x2008)]).toEqual([0xe9, 0x04, 0x02, 0x20, 0xde, 0xad, 0xbe, 0xef]);
    expect([...merged.subarray(0x8000, 0x8004)]).toEqual([0xaa, 0x50, 0x01, 0x02]);
    expect([...merged.subarray(0x10000, 0x10008)]).toEqual([0xe9, 0x07, 0x02, 0x20, 0x54, 0x41, 0x42, 0x35]);
    // Erased 0xFF flash gap before bootloader
    expect(merged[0]).toBe(0xff);
    // `pocket_app` PKBS slot at 0x410000 carrying valid `.pkb` bundle ("PKBD")
    const slot = decodePartitionSlot(merged.subarray(M5STACK_TAB5_APP_PARTITION_OFFSET));
    expect(new TextDecoder().decode(slot.bundle.subarray(0, 4))).toBe("PKBD");

    // 4. `pocket +m5stack-tab5 pack --deploy -- --app-only --dry-run`
    //    emits a fast single-partition esptool write_flash at 0x410000
    const appOnlyDeploy = runPocket(tab5Example, [
      "+m5stack-tab5", "pack",
      "--runtime", runtimeDir,
      "--out", mergedOut,
      "--deploy",
      "--", "--app-only", "--dry-run", "--port", "/dev/cu.usbmodemTAB5", "--esptool", "esptool.py",
    ]);
    expect(appOnlyDeploy.exitCode, appOnlyDeploy.stderr.toString()).toBe(0);
    const appOnlyOut = appOnlyDeploy.stdout.toString();
    expect(appOnlyOut).toContain("dry-run: esptool.py --chip esp32p4 -p /dev/cu.usbmodemTAB5 -b 460800 write_flash");
    expect(appOnlyOut).toContain("0x410000");
    expect(appOnlyOut).not.toContain("0x2000");

    // 5. `pocket +m5stack-tab5 pack --deploy -- --merged --dry-run` writes 0x0 merged image
    const mergedDeploy = runPocket(tab5Example, [
      "+m5stack-tab5", "pack",
      "--runtime", runtimeDir,
      "--out", mergedOut,
      "--deploy",
      "--", "--merged", "--dry-run", "--port", "/dev/cu.usbmodemTAB5", "--esptool", "esptool.py",
    ]);
    expect(mergedDeploy.exitCode, mergedDeploy.stderr.toString()).toBe(0);
    expect(mergedDeploy.stdout.toString()).toContain(`0x0 ${mergedOut}`);

    // 6. Publish a `pocket-runtime-release/1` release and pack directly from HTTP manifestUrl
    const releaseDir = join(dir, "release");
    const manifest = await prepareRuntimeRelease(
      {
        version: "0.1.0",
        revision: "c".repeat(40),
        repository: "pocket-nexus/pocket-targets",
        pocketjs: "v0.17.0",
        runtimes: { "m5stack-tab5": runtimeDir },
      },
      releaseDir,
    );
    let downloads = 0;
    const server = Bun.serve({
      port: 0,
      hostname: "127.0.0.1",
      fetch(req) {
        const file = new URL(req.url).pathname.slice(1);
        if (file === "pocket-runtime-release.json") return Response.json(manifest);
        if (file === manifest.runtimes["m5stack-tab5"]?.file) {
          downloads++;
          return new Response(readFileSync(join(releaseDir, file)));
        }
        return new Response("not found", { status: 404 });
      },
    });
    try {
      const releaseOut = join(dir, "from-release.bin");
      const cacheDir = join(dir, "cache");
      const fromRelease = await runPocketAsync(
        tab5Example,
        [
          "+m5stack-tab5", "pack",
          "--manifest-url", `${server.url}pocket-runtime-release.json`,
          "--out", releaseOut,
        ],
        { POCKET_NEXUS_CACHE_DIR: cacheDir },
      );
      expect(fromRelease.exitCode, fromRelease.stderr + fromRelease.stdout).toBe(0);
      expect(downloads).toBe(1);
      expect(readFileSync(releaseOut)).toEqual(readFileSync(mergedOut));
    } finally {
      server.stop(true);
    }
  }, 120_000);
});
