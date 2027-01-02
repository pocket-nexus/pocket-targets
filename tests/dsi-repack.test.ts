import { describe, expect, test } from "bun:test";
import {
  bannerCrc16,
  writeBannerTitle,
  DSI_BUNDLE_CAPACITY,
  DSI_BUNDLE_HEADER_BYTES,
  DSI_BUNDLE_MAGIC,
  DSI_RUNTIME_FILE,
  DSI_RUNTIME_TARGET,
  repackDsi,
  writeBundleSlot,
} from "../kits/dsi/index.ts";
import type { RepackInput } from "@pocketjs/framework/repack";

const MAGIC = new TextEncoder().encode(DSI_BUNDLE_MAGIC);
const SLOT_END = (at: number) => at + DSI_BUNDLE_HEADER_BYTES + DSI_BUNDLE_CAPACITY;

/** A ROM-shaped image: filler, then one slot laid out as kits/dsi/runtime/bundle.c lays it out. */
function romWithSlot({ at = 4096, filler = 0x5a, capacity = DSI_BUNDLE_CAPACITY } = {}): Uint8Array {
  const rom = new Uint8Array(at + DSI_BUNDLE_HEADER_BYTES + capacity + 512).fill(filler);
  rom.set(MAGIC, at);
  new DataView(rom.buffer).setUint32(at + 8, capacity, true);
  return rom;
}

function bytes(length: number, seed = 1): Uint8Array {
  return Uint8Array.from({ length }, (_, index) => (index * 31 + seed) & 0xff);
}

describe("writeBundleSlot", () => {
  test("writes the header and the bundle into the slot, and changes nothing else", () => {
    const at = 4096;
    const rom = romWithSlot({ at });
    const before = rom.slice();
    const bundle = bytes(1000);
    const out = writeBundleSlot(rom, bundle);

    expect(out.length).toBe(rom.length);
    expect(rom).toEqual(before);
    expect(out.subarray(0, at)).toEqual(rom.subarray(0, at));
    expect(out.subarray(SLOT_END(at))).toEqual(rom.subarray(SLOT_END(at)));
    const view = new DataView(out.buffer);
    expect(out.subarray(at, at + 8)).toEqual(MAGIC);
    expect(view.getUint32(at + 8, true)).toBe(DSI_BUNDLE_CAPACITY);
    expect(view.getUint32(at + 12, true)).toBe(bundle.length);
    expect(out.subarray(at + DSI_BUNDLE_HEADER_BYTES, at + DSI_BUNDLE_HEADER_BYTES + bundle.length)).toEqual(bundle);
    expect(out.subarray(at + DSI_BUNDLE_HEADER_BYTES + bundle.length, SLOT_END(at)).every(byte => byte === 0)).toBe(true);
  });

  test("a second bundle replaces the first completely, including its tail", () => {
    const at = 64;
    const rom = romWithSlot({ at, filler: 0 });
    const first = writeBundleSlot(rom, bytes(9000, 7));
    const second = writeBundleSlot(first, bytes(10, 9));
    expect(new DataView(second.buffer).getUint32(at + 12, true)).toBe(10);
    expect(second.subarray(at + DSI_BUNDLE_HEADER_BYTES + 10, SLOT_END(at)).every(byte => byte === 0)).toBe(true);
  });

  test("a bundle of exactly the capacity fits", () => {
    const out = writeBundleSlot(romWithSlot(), bytes(DSI_BUNDLE_CAPACITY, 3));
    expect(new DataView(out.buffer).getUint32(4096 + 12, true)).toBe(DSI_BUNDLE_CAPACITY);
  });

  test("refuses an empty or oversized bundle", () => {
    const rom = romWithSlot();
    expect(() => writeBundleSlot(rom, new Uint8Array(0))).toThrow("the bundle is empty");
    expect(() => writeBundleSlot(rom, bytes(DSI_BUNDLE_CAPACITY + 1))).toThrow("the ROM's slot holds");
  });

  test("refuses a ROM without exactly one slot", () => {
    const none = new Uint8Array(8192).fill(0x5a);
    expect(() => writeBundleSlot(none, bytes(8))).toThrow("the ROM has 0 bundle slots");
    const twice = romWithSlot();
    twice.set(MAGIC, 100);
    expect(() => writeBundleSlot(twice, bytes(8))).toThrow("the ROM has 2 bundle slots");
  });

  test("refuses a slot of another capacity and a truncated slot", () => {
    expect(() => writeBundleSlot(romWithSlot({ capacity: 1024 }), bytes(8))).toThrow("another capacity");
    const short = romWithSlot();
    expect(() => writeBundleSlot(short.subarray(0, 4096 + DSI_BUNDLE_HEADER_BYTES + 1000), bytes(8))).toThrow("truncated");
  });
});

describe("repackDsi", () => {
  const identity = { id: "dev.pocketjs.nintendo-dsi.hello", title: "PocketJS on the DSi", author: "PocketJS", version: "0.1.0" };

  test("refuses a runtime directory without its manifest", async () => {
    const input: RepackInput = {
      runtime: new Map([[DSI_RUNTIME_FILE, romWithSlot()]]),
      bundle: bytes(8),
      identity,
    };
    await expect(repackDsi(input)).rejects.toThrow("the runtime has no runtime.json");
  });

  test("refuses a runtime directory built for another host", async () => {
    const manifest = new TextEncoder().encode(JSON.stringify({ target: "garmin-nuvi250", hostAbi: 12, files: {} }));
    const input: RepackInput = {
      runtime: new Map([[DSI_RUNTIME_FILE, romWithSlot()], ["runtime.json", manifest]]),
      bundle: bytes(8),
      identity,
    };
    await expect(repackDsi(input)).rejects.toThrow(`this runtime is for "garmin-nuvi250", not "${DSI_RUNTIME_TARGET}"`);
  });

  test("the runtime target is the host contract's id", () => {
    expect(DSI_RUNTIME_TARGET).toBe("nintendo-dsi");
    expect(DSI_RUNTIME_FILE).toBe("runtime.nds");
  });
});

describe("writeBannerTitle", () => {
  const BANNER = 0x400;
  /** A ROM whose header names a banner of the given version at BANNER, filled with a pattern. */
  function romWithBanner(version = 1): Uint8Array {
    const rom = new Uint8Array(BANNER + 0x2400).fill(0x33);
    const view = new DataView(rom.buffer);
    view.setUint32(0x68, BANNER, true);
    view.setUint16(BANNER, version, true);
    return rom;
  }
  const title = (rom: Uint8Array, slot: number) => new TextDecoder("utf-16le").decode(rom.subarray(slot, slot + 0x100)).split("\0")[0];

  test("the CRC-16 is the banner's: the check value of 123456789 is 0x4b37", () => {
    expect(bannerCrc16(new TextEncoder().encode("123456789"))).toBe(0x4b37);
  });

  test("writes the title and author into every title slot and recomputes the banner's CRC", () => {
    const rom = romWithBanner();
    const out = writeBannerTitle(rom, { title: "Hello DSi", author: "Pocket Nexus" });
    for (let language = 0; language < 6; language++) {
      expect(title(out, BANNER + 0x240 + language * 0x100)).toBe("Hello DSi\nPocket Nexus");
    }
    const crc = new DataView(out.buffer).getUint16(BANNER + 2, true);
    expect(crc).toBe(bannerCrc16(out.subarray(BANNER + 0x20, BANNER + 0x840)));
    // Nothing else changes but the CRC and the title slots.
    const titles = (index: number) => index >= BANNER + 0x240 && index < BANNER + 0x240 + 6 * 0x100;
    for (let index = 0; index < rom.length; index++) {
      if (titles(index) || index === BANNER + 2 || index === BANNER + 3) continue;
      if (out[index] !== rom[index]) throw new Error(`byte ${index} changed`);
    }
  });

  test("a long title is cut to the slot, and the terminator fits", () => {
    const out = writeBannerTitle(romWithBanner(), { title: "x".repeat(200), author: "y".repeat(200) });
    const text = title(out, BANNER + 0x240);
    expect(text.length).toBeLessThanOrEqual(81);
    expect(text.startsWith("x".repeat(40))).toBe(true);
  });

  test("refuses a banner newer than version 1, whose later CRCs this does not recompute", () => {
    expect(() => writeBannerTitle(romWithBanner(2), { title: "a", author: "b" })).toThrow("version 1 only");
    expect(() => writeBannerTitle(romWithBanner(3), { title: "a", author: "b" })).toThrow("version 1 only");
  });

  test("refuses a ROM with no banner, a truncated banner, or a banner of an unknown version", () => {
    expect(() => writeBannerTitle(new Uint8Array(0x100), { title: "a", author: "b" })).toThrow("banner is missing or truncated");
    expect(() => writeBannerTitle(romWithBanner().subarray(0, BANNER + 0x100), { title: "a", author: "b" })).toThrow("banner is missing or truncated");
    expect(() => writeBannerTitle(romWithBanner(9), { title: "a", author: "b" })).toThrow("version 1 only");
  });
});
