// Pure Web-platform ESP32 firmware merger and partition repacker.
// Uses Web-platform APIs only (no Node or Bun built-ins) so browsers and
// Cloudflare Workers can produce flashable ESP32 images without Python/esptool.
import {
  admitRepackBundle,
  checkIdentity,
  readRuntime,
  type RepackInput,
} from "@pocketjs/framework/repack";
import { encodePartitionSlot } from "./partition-slot.ts";

export const FLASH_LAYOUT_FILE = "flash-layout.json";
const FLASH_SECTOR_BYTES = 4096;

export interface Esp32FlashSegmentSpec {
  readonly offset: number;
  readonly file: string;
}

/** Stored beside prebuilt ESP32 runtime binaries inside the runtime directory. */
export interface Esp32FlashLayout {
  readonly schema: "pocket-esp32-flash-layout/1";
  readonly chip: string;
  readonly flashSizeBytes: number;
  readonly flashMode?: string;
  readonly flashFreq?: string;
  readonly appPartition: {
    readonly name: string;
    readonly offset: number;
    readonly size: number;
  };
  /** Prebuilt runtime segments (bootloader, partition table, factory app) and their flash offsets. */
  readonly segments: readonly Esp32FlashSegmentSpec[];
}

export interface FlashSegment {
  readonly offset: number;
  readonly bytes: Uint8Array;
  readonly label?: string;
}

export function parseFlashLayout(bytes: Uint8Array): Esp32FlashLayout {
  let raw: unknown;
  try {
    raw = JSON.parse(new TextDecoder().decode(bytes));
  } catch {
    throw new Error(`esp32 repack: ${FLASH_LAYOUT_FILE} is not valid JSON`);
  }
  const layout = raw as Esp32FlashLayout;
  if (!layout || layout.schema !== "pocket-esp32-flash-layout/1") {
    throw new Error(`esp32 repack: unsupported ${FLASH_LAYOUT_FILE} schema`);
  }
  if (typeof layout.chip !== "string" || !layout.chip) {
    throw new Error(`esp32 repack: ${FLASH_LAYOUT_FILE} missing chip`);
  }
  if (!Number.isSafeInteger(layout.flashSizeBytes) || layout.flashSizeBytes <= 0) {
    throw new Error(`esp32 repack: invalid flashSizeBytes`);
  }
  const part = layout.appPartition;
  if (
    !part ||
    typeof part.name !== "string" ||
    !Number.isSafeInteger(part.offset) ||
    part.offset < 0 ||
    !Number.isSafeInteger(part.size) ||
    part.size <= 0 ||
    part.offset + part.size > layout.flashSizeBytes
  ) {
    throw new Error(`esp32 repack: invalid appPartition bounds`);
  }
  if (!Array.isArray(layout.segments) || layout.segments.length === 0) {
    throw new Error(`esp32 repack: ${FLASH_LAYOUT_FILE} lists no firmware segments`);
  }
  for (const seg of layout.segments) {
    if (
      !seg ||
      typeof seg.file !== "string" ||
      !seg.file ||
      !Number.isSafeInteger(seg.offset) ||
      seg.offset < 0
    ) {
      throw new Error(`esp32 repack: invalid flash segment entry`);
    }
  }
  return layout;
}

/** Merge binary flash segments from offset 0x0 with 0xFF erased-flash padding. */
export function mergeFlashSegments(
  segments: readonly FlashSegment[],
  flashSizeBytes: number,
  alignEnd = FLASH_SECTOR_BYTES,
): Uint8Array {
  if (!segments.length) throw new Error("esp32 repack: no flash segments to merge");
  const sorted = [...segments].sort((a, b) => a.offset - b.offset);
  let cursor = 0;
  for (const seg of sorted) {
    if (seg.offset < 0 || seg.offset + seg.bytes.length > flashSizeBytes) {
      throw new Error(
        `esp32 repack: segment ${seg.label ?? "unknown"} at 0x${seg.offset.toString(16)} (${seg.bytes.length} B) exceeds flash size 0x${flashSizeBytes.toString(16)}`,
      );
    }
    if (seg.offset < cursor) {
      throw new Error(
        `esp32 repack: segment ${seg.label ?? "unknown"} at 0x${seg.offset.toString(16)} overlaps previous segment ending at 0x${cursor.toString(16)}`,
      );
    }
    cursor = seg.offset + seg.bytes.length;
  }
  const paddedEnd = Math.min(
    flashSizeBytes,
    alignEnd > 1 ? Math.ceil(cursor / alignEnd) * alignEnd : cursor,
  );
  const out = new Uint8Array(paddedEnd);
  out.fill(0xff);
  for (const seg of sorted) {
    out.set(seg.bytes, seg.offset);
  }
  return out;
}

export interface Esp32RepackOptions {
  /** Expected host contract ID (e.g. "m5stack-tab5"). */
  readonly target: string;
  /** Emit only the `pocket_app` partition slot image instead of a full 0x0 merged flash image. */
  readonly appSlotOnly?: boolean;
}

/** Create a pure-bytes `genericRuntime.repack` function for an ESP32 board. */
export function createEsp32Repacker(options: Esp32RepackOptions) {
  return async function repackEsp32(input: RepackInput): Promise<Uint8Array> {
    checkIdentity(input.identity);
    const runtime = await readRuntime(input.runtime, options.target);
    const admitted = await admitRepackBundle(input.bundle, runtime, input.identity);
    const layoutBytes = input.runtime.get(FLASH_LAYOUT_FILE);
    if (!layoutBytes) {
      throw new Error(`esp32 repack: runtime is missing ${FLASH_LAYOUT_FILE}`);
    }
    const layout = parseFlashLayout(layoutBytes);
    const slot = encodePartitionSlot(admitted.bytes, layout.appPartition.size);
    if (options.appSlotOnly) return slot;

    const segments: FlashSegment[] = layout.segments.map((seg) => {
      const bytes = input.runtime.get(seg.file);
      if (!bytes) {
        throw new Error(`esp32 repack: runtime is missing segment file ${seg.file}`);
      }
      return { offset: seg.offset, bytes, label: seg.file };
    });
    segments.push({
      offset: layout.appPartition.offset,
      bytes: slot,
      label: layout.appPartition.name,
    });
    return mergeFlashSegments(segments, layout.flashSizeBytes);
  };
}
