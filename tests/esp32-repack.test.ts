import { describe, expect, test } from "bun:test";
import { builtinModules } from "node:module";
import { join, resolve } from "node:path";
import {
  decodePartitionSlot,
  encodePartitionSlot,
  POCKET_APP_SLOT_HEADER_SIZE,
  POCKET_APP_SLOT_MAGIC,
} from "../kit/esp32/partition-slot.ts";
import { mergeFlashSegments } from "../kit/esp32/repack.ts";

const root = resolve(import.meta.dir, "..");

describe("ESP32 partition slot & merged-bin repacker", () => {
  test("partition slot round-trips 64-byte aligned payload and rejects corruption", () => {
    const bundle = new Uint8Array(128);
    bundle.set(new TextEncoder().encode("PKBD"), 0);
    for (let i = 4; i < bundle.length; i++) bundle[i] = (i * 37) & 0xff;

    const slot = encodePartitionSlot(bundle, 4096);
    expect(slot.length).toBe(POCKET_APP_SLOT_HEADER_SIZE + bundle.length);
    const view = new DataView(slot.buffer);
    expect(view.getUint32(0, true)).toBe(POCKET_APP_SLOT_MAGIC);
    expect(view.getUint32(16, true)).toBe(bundle.length);

    const decoded = decodePartitionSlot(slot);
    expect(decoded.bundleSize).toBe(bundle.length);
    expect(decoded.bundle).toEqual(bundle);

    // Rejects partition overflow.
    expect(() => encodePartitionSlot(bundle, 100)).toThrow("exceeds partition size");

    // Rejects tampered payload byte.
    const tampered = slot.slice();
    tampered[POCKET_APP_SLOT_HEADER_SIZE + 10] ^= 0x01;
    expect(() => decodePartitionSlot(tampered)).toThrow("FNV-1a64 mismatch");

    // Rejects erased flash (0xFF).
    const erased = new Uint8Array(256).fill(0xff);
    expect(() => decodePartitionSlot(erased)).toThrow("bad magic");
  });

  test("mergeFlashSegments places segments at exact offsets with 0xFF gaps and rejects overlaps", () => {
    const boot = new Uint8Array([0xe9, 0x01, 0x02, 0x03]);
    const part = new Uint8Array([0xaa, 0x50, 0x01, 0x02]);
    const app = new Uint8Array([0x50, 0x4b, 0x42, 0x53]);
    const merged = mergeFlashSegments(
      [
        { offset: 0x10000, bytes: app, label: "app" },
        { offset: 0x2000, bytes: boot, label: "bootloader" },
        { offset: 0x8000, bytes: part, label: "partitions" },
      ],
      16 * 1024 * 1024,
    );
    expect(merged.length).toBe(0x11000); // rounded up to 4KB sector
    expect(merged[0]).toBe(0xff);
    expect(merged[0x1fff]).toBe(0xff);
    expect([...merged.subarray(0x2000, 0x2004)]).toEqual([0xe9, 0x01, 0x02, 0x03]);
    expect(merged[0x2004]).toBe(0xff);
    expect([...merged.subarray(0x8000, 0x8004)]).toEqual([0xaa, 0x50, 0x01, 0x02]);
    expect([...merged.subarray(0x10000, 0x10004)]).toEqual([0x50, 0x4b, 0x42, 0x53]);

    expect(() =>
      mergeFlashSegments(
        [
          { offset: 0x2000, bytes: new Uint8Array(0x7000), label: "big-boot" },
          { offset: 0x8000, bytes: part, label: "partitions" },
        ],
        16 * 1024 * 1024,
      ),
    ).toThrow("overlaps");
  });

  test("kit/esp32/repack.ts and partition-slot.ts bundle for browsers/Workers with zero Node or Bun APIs", async () => {
    const escape = (name: string) => name.replace(/[.*+?^${}()|[\]\\/]/g, "\\$&");
    const BUILTIN = new RegExp(`^(node:.*|bun:.*|bun|${builtinModules.map(escape).join("|")})(/.*)?$`);
    const HOST_APIS = /\bBun\.|\bprocess\.|\brequire\(|__dirname|__filename|import\.meta\.(dir|path|file|main)\b|\bDeno\./g;

    for (const rel of ["kit/esp32/partition-slot.ts", "kit/esp32/repack.ts"]) {
      const builtins: string[] = [];
      const result = await Bun.build({
        entrypoints: [join(root, rel)],
        target: "browser",
        format: "esm",
        plugins: [{
          name: "check-builtins",
          setup(build) {
            build.onResolve({ filter: BUILTIN }, (args) => {
              builtins.push(`${args.path} (from ${args.importer})`);
              return { path: args.path, external: true };
            });
          },
        }],
      });
      expect(result.success, result.logs.map((l) => l.message).join("\n")).toBe(true);
      expect(builtins).toEqual([]);
      expect((await result.outputs[0]!.text()).match(HOST_APIS) ?? []).toEqual([]);
    }
  });
});
