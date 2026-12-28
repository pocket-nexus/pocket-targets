// What a finger does to an orb, and an orb's entrance. Both move the marks of
// a finished frame, so they work on every state alike.
//
// Marks gather in a halo around the fingertip instead of under it: those
// outside are drawn in, those the finger would cover are pushed out to its
// edge, and the state stays readable while it bends.
import { CELL } from "./ink.ts";

/** Radius in pixels of what a fingertip covers. */
const FINGERTIP = 54;
/** Distance past the fingertip at which the pull has fallen to 1/e. */
const RANGE = 85;
const PULL = 0.62;
const PUSH = 0.92;
/** Time in ms for the field to follow the finger. */
const EASE = 110;
/** The table is indexed by squared distance >> SHIFT. */
const SHIFT = 5;
const REACH = FINGERTIP + 2 * RANGE;

// Q8 share of the way to the finger, negative for away from it.
const shares = Int32Array.from({ length: ((REACH * REACH) >> SHIFT) + 1 }, (_, i) => {
  const distance = Math.sqrt((i + 0.5) * (1 << SHIFT));
  const past = distance - FINGERTIP;
  const amount = past < 0 ? PUSH : PULL * Math.exp(-((past / RANGE) ** 2));
  return Math.round(((amount * past) / distance) * 256);
});

export interface TouchField {
  /** Moves the first `count` marks of `words`. `finger`: where it is down, if it is. */
  apply(words: Int32Array, count: number, dt: number, finger: { x: number; y: number } | undefined): void;
}

export function createTouchField(): TouchField {
  let strength = 0;
  let x = 0;
  let y = 0;
  return {
    apply(words, count, dt, finger) {
      const ease = 1 - Math.exp(-dt / EASE);
      if (finger) {
        // A new touch starts at the finger; a drag trails it.
        const follow = strength < 0.02 ? 1 : ease;
        x += (finger.x - x) * follow;
        y += (finger.y - y) * follow;
      }
      strength += ((finger ? 1 : 0) - strength) * ease;
      const gain = Math.round(strength * 256);
      if (gain === 0) return;
      const fx = Math.round(x) - CELL / 2;
      const fy = Math.round(y) - CELL / 2;
      for (let i = count * 2 - 2; i >= 0; i -= 2) {
        const word = words[i]!;
        const dx = fx - (word & 0xffff);
        const dy = fy - (word >> 16);
        const share = shares[(dx * dx + dy * dy) >> SHIFT];
        // The halves of a position are never negative, so they move by adding.
        if (share) words[i] = word + ((dx * share * gain) >> 16) + (((dy * share * gain) >> 16) << 16);
      }
    },
  };
}

/** Scales the marks around a center: an orb that comes in grows to its size. */
export function scaleMarks(words: Int32Array, count: number, centerX: number, centerY: number, scale: number): void {
  const share = Math.round(scale * 256);
  const cx = centerX - CELL / 2;
  const cy = centerY - CELL / 2;
  for (let i = 0; i < count * 2; i += 2) {
    const word = words[i]!;
    const x = cx + ((((word & 0xffff) - cx) * share) >> 8);
    const y = cy + ((((word >> 16) - cy) * share) >> 8);
    words[i] = x + (y << 16);
  }
}
