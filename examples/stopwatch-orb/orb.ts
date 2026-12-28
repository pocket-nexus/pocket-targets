// A sphere of dots that turns, with a scan meridian, and bends toward a
// finger. The layout follows `frameGlobe` of thinking-orbs 0.3.2 (MIT,
// Copyright Jakub Antalik, https://github.com/Jakubantalik/Libraries.dev).
//
// The dots are points of one node: `update` writes a position and an atlas
// cell per dot, and one `setPoints` call hands them to the engine. The per-dot
// arithmetic is 32-bit integer: the ESP32-S3 has no double-precision FPU, and
// QuickJS numbers that are not integers are doubles.
import { loadPointAtlas, type PointAtlas } from "@pocketjs/framework/points";

/** Side of an atlas cell in pixels. */
const DOT_BOX = 8;
/** Size and brightness steps, one cell each. */
const LEVELS = 16;
const DEPTH_LEVELS = 12;
/** The font slot that holds the dots; the app has no text in it. */
const DOT_SLOT = 63;

const TILT = 0.4;
const SPIN = 0.9; // rad/s
const SCAN = 3.6; // rad/s, relative to the sphere
/** Distance in pixels at which the finger's pull has fallen to 1/e. */
const PULL_RANGE = 110;
const PULL_MAX = 0.6;
/** Time in ms for the pull to follow the finger. */
const PULL_EASE = 120;
/** The pull table is indexed by squared distance >> PULL_SHIFT. */
const PULL_SHIFT = 7;

const Q = 1024; // unit vectors

export interface Orb {
  /** Two words per dot, as `setPoints` takes them. */
  readonly words: Int32Array;
  readonly count: number;
  /** Positions at `now` (ms). `down` and `x`, `y`: the finger, in pixels. */
  update(now: number, down: boolean, x: number, y: number): void;
}

/** One disc per level; its coverage carries the brightness. */
export function loadDots(): PointAtlas {
  const size = DOT_BOX * DOT_BOX;
  const coverage = new Uint8Array(LEVELS * size);
  const center = (DOT_BOX - 1) / 2;
  for (let level = 0; level < LEVELS; level++) {
    const radius = 0.8 + level * 0.18;
    const brightness = Math.min(1, 0.3 + level * 0.06);
    for (let i = 0; i < size; i++) {
      const dx = (i % DOT_BOX) - center;
      const dy = ((i / DOT_BOX) | 0) - center;
      const inside = Math.max(0, Math.min(1, radius + 0.5 - Math.sqrt(dx * dx + dy * dy)));
      coverage[level * size + i] = Math.round(inside * brightness * 255);
    }
  }
  return loadPointAtlas(DOT_SLOT, DOT_BOX, DOT_BOX, coverage);
}

/** Rings of latitude, about `target` dots in total: each ring's latitude and dot count. */
function lattice(target: number): { lat: number; count: number }[] {
  if (target <= 0) return [];
  const rings = Math.max(2, Math.round(Math.sqrt(target / 1.66)));
  const density = (target / rings) * (Math.PI / 2);
  return Array.from({ length: rings + 1 }, (_, ring) => {
    const lat = -Math.PI / 2 + (ring / rings) * Math.PI;
    return { lat, count: Math.max(1, Math.round(Math.cos(lat) * density)) };
  });
}

export function createOrb(target: number, centerX: number, centerY: number, radius: number): Orb {
  const rings = lattice(target);
  const count = rings.reduce((sum, ring) => sum + ring.count, 0);
  const words = new Int32Array(count * 2);
  // Unit vectors in the equator's plane, x then z per dot.
  const unit = new Int32Array(count * 2);
  let at = 0;
  for (const { lat, count } of rings) {
    for (let i = 0; i < count; i++) {
      const lon = (i / count) * 2 * Math.PI;
      unit[at++] = Math.round(Math.cos(lat) * Math.cos(lon) * Q);
      unit[at++] = Math.round(Math.cos(lat) * Math.sin(lon) * Q);
    }
  }
  // The tilt is fixed, so a ring's latitude contributes constants: its share
  // of the screen row (Q8 pixels) and of the depth (Q10). `ends` is where the
  // ring's dots end in `unit` and `words`.
  let end = 0;
  const ends = Int32Array.from(rings, (ring) => (end += ring.count * 2));
  const rows = Int32Array.from(rings, (ring) => Math.round(Math.sin(ring.lat) * Math.cos(TILT) * radius * 256));
  const depths = Int32Array.from(rings, (ring) => Math.round(Math.sin(ring.lat) * Math.sin(TILT) * Q));
  const tiltRow = Math.round(Math.sin(TILT) * radius * 256);
  const tiltDepth = Math.round(Math.cos(TILT) * Q);
  const originX = Math.round(centerX - DOT_BOX / 2);
  const originY = Math.round(centerY - DOT_BOX / 2);

  // Q8 share of the way to the finger, by squared distance.
  const reach = PULL_RANGE * 3;
  const pull = new Int32Array(((reach * reach) >> PULL_SHIFT) + 1);
  for (let i = 0; i < pull.length; i++) {
    pull[i] = Math.round(PULL_MAX * 256 * Math.exp(-(i << PULL_SHIFT) / (PULL_RANGE * PULL_RANGE)));
  }

  let last = 0;
  let strength = 0; // 0..1
  let fingerX = 0;
  let fingerY = 0;

  return {
    words,
    count,
    update(now, down, x, y) {
      const dt = last === 0 ? 16 : Math.min(100, now - last);
      last = now;
      const ease = 1 - Math.exp(-dt / PULL_EASE);
      if (down) {
        // A new touch starts at the finger; a drag trails it.
        const follow = strength < 0.02 ? 1 : ease;
        fingerX += (x - fingerX) * follow;
        fingerY += (y - fingerY) * follow;
      }
      strength += ((down ? 1 : 0) - strength) * ease;

      const seconds = now / 1000;
      const yaw = (seconds * SPIN) % (2 * Math.PI);
      const scan = (seconds * SCAN) % (2 * Math.PI);
      const cos = Math.round(Math.cos(yaw) * Q);
      const sin = Math.round(Math.sin(yaw) * Q);
      const cosX = Math.round(Math.cos(yaw) * radius * 256);
      const sinX = Math.round(Math.sin(yaw) * radius * 256);
      const scanX = Math.round(Math.cos(scan) * Q);
      const scanZ = Math.round(Math.sin(scan) * Q);
      const gain = Math.round(strength * 256);
      const fx = Math.round(fingerX) - (DOT_BOX >> 1);
      const fy = Math.round(fingerY) - (DOT_BOX >> 1);
      const pullEnd = pull.length;

      let i = 0;
      for (let ring = 0; ring < ends.length; ring++) {
        const end = ends[ring]!;
        const row = rows[ring]!;
        const ringDepth = depths[ring]!;
        while (i < end) {
          const vx = unit[i]!;
          const vz = unit[i + 1]!;
          const z = (vz * cos - vx * sin) >> 10;
          let px = originX + ((vx * cosX + vz * sinX) >> 18);
          let py = originY - ((row - ((z * tiltRow) >> 10)) >> 8);
          const depth = ringDepth + ((z * tiltDepth) >> 10);
          let level = ((depth + Q) * DEPTH_LEVELS) >> 11;
          const lit = (vx * scanX + vz * scanZ) >> 10;
          if (lit > 860 && depth > 0) level += (lit - 820) >> 5;
          if (gain > 0) {
            const dx = fx - px;
            const dy = fy - py;
            const at = (dx * dx + dy * dy) >> PULL_SHIFT;
            if (at < pullEnd) {
              const share = pull[at]! * gain;
              px += (dx * share) >> 16;
              py += (dy * share) >> 16;
            }
          }
          words[i] = (px & 0xffff) | (py << 16);
          words[i + 1] = level < 0 ? 0 : level >= LEVELS ? LEVELS - 1 : level;
          i += 2;
        }
      }
    },
  };
}
