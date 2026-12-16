// Pure Web-platform binary format for a PocketJS `.pkb` bundle stored in an
// MCU XIP flash partition (`pocket_app`). No Node or Bun APIs.
//
// Layout (little-endian, 64 bytes header so `.pkb` begins at 64-byte alignment):
//   [0..4)   magic        "PKBS" (0x53424B50)
//   [4..8)   version      1
//   [8..12)  flags        0
//   [12..16) headerSize   64
//   [16..20) bundleSize   exact byte length of the `.pkb` payload
//   [20..24) reserved0    0
//   [24..32) bundleFnv64  FNV-1a64 over the `.pkb` bytes
//   [32..64) reserved     zeros
//   [64..64+bundleSize)   exact `.pkb` bytes, read in place via XIP mmap

export const POCKET_APP_SLOT_MAGIC = 0x53424b50; // "PKBS" LE
export const POCKET_APP_SLOT_VERSION = 1;
export const POCKET_APP_SLOT_HEADER_SIZE = 64;
export const POCKET_APP_SLOT_MIN_BUNDLE = 72; // 64B .pkb header + 8B footer

const FNV_OFFSET_BASIS = 0xcbf29ce484222325n;
const FNV_PRIME = 0x100000001b3n;
const MASK_64 = 0xffffffffffffffffn;

export function fnv1a64(bytes: Uint8Array): bigint {
  let hash = FNV_OFFSET_BASIS;
  for (let i = 0; i < bytes.length; i++) {
    hash ^= BigInt(bytes[i]!);
    hash = (hash * FNV_PRIME) & MASK_64;
  }
  return hash;
}

export interface DecodedPartitionSlot {
  readonly version: number;
  readonly flags: number;
  readonly bundleSize: number;
  readonly bundleFnv64: bigint;
  readonly bundle: Uint8Array;
}

/** Wrap a compiled `.pkb` bundle into a 64-byte-aligned flash partition image. */
export function encodePartitionSlot(bundle: Uint8Array, partitionSize?: number): Uint8Array {
  if (bundle.length < POCKET_APP_SLOT_MIN_BUNDLE) {
    throw new Error(`pocket_app slot: bundle too small (${bundle.length} bytes)`);
  }
  const total = POCKET_APP_SLOT_HEADER_SIZE + bundle.length;
  if (partitionSize !== undefined && total > partitionSize) {
    throw new Error(
      `pocket_app slot: bundle (${bundle.length} B + ${POCKET_APP_SLOT_HEADER_SIZE} B header) exceeds partition size (${partitionSize} B)`,
    );
  }
  const out = new Uint8Array(total);
  const view = new DataView(out.buffer);
  view.setUint32(0, POCKET_APP_SLOT_MAGIC, true);
  view.setUint32(4, POCKET_APP_SLOT_VERSION, true);
  view.setUint32(8, 0, true);
  view.setUint32(12, POCKET_APP_SLOT_HEADER_SIZE, true);
  view.setUint32(16, bundle.length, true);
  view.setUint32(20, 0, true);
  view.setBigUint64(24, fnv1a64(bundle), true);
  out.set(bundle, POCKET_APP_SLOT_HEADER_SIZE);
  return out;
}

/** Decode and verify a `PKBS` partition slot from raw flash/image bytes. */
export function decodePartitionSlot(bytes: Uint8Array): DecodedPartitionSlot {
  if (bytes.length < POCKET_APP_SLOT_HEADER_SIZE) {
    throw new Error("pocket_app slot: truncated header");
  }
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (view.getUint32(0, true) !== POCKET_APP_SLOT_MAGIC) {
    throw new Error("pocket_app slot: bad magic (partition empty or invalid)");
  }
  const version = view.getUint32(4, true);
  if (version !== POCKET_APP_SLOT_VERSION) {
    throw new Error(`pocket_app slot: unsupported version ${version}`);
  }
  const flags = view.getUint32(8, true);
  if (flags !== 0) throw new Error(`pocket_app slot: unsupported flags ${flags}`);
  const headerSize = view.getUint32(12, true);
  if (headerSize !== POCKET_APP_SLOT_HEADER_SIZE) {
    throw new Error(`pocket_app slot: unexpected header size ${headerSize}`);
  }
  const bundleSize = view.getUint32(16, true);
  if (view.getUint32(20, true) !== 0) {
    throw new Error("pocket_app slot: nonzero reserved word");
  }
  if (bundleSize < POCKET_APP_SLOT_MIN_BUNDLE || headerSize + bundleSize > bytes.length) {
    throw new Error(`pocket_app slot: bundle size ${bundleSize} out of bounds`);
  }
  for (let i = 32; i < POCKET_APP_SLOT_HEADER_SIZE; i++) {
    if (bytes[i] !== 0) throw new Error("pocket_app slot: nonzero reserved padding");
  }
  const expectedHash = view.getBigUint64(24, true);
  const bundle = bytes.subarray(headerSize, headerSize + bundleSize);
  if (fnv1a64(bundle) !== expectedHash) {
    throw new Error("pocket_app slot: bundle FNV-1a64 mismatch");
  }
  return { version, flags, bundleSize, bundleFnv64: expectedHash, bundle };
}
