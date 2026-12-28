// The dial around the screen: one marker per state along the bezel. A finger
// that lands on the rim turns it; one that lands inside plays with the orb.
import { CELL, disc } from "./ink.ts";

const CENTER = 233;
/** Radius of the ring of markers. */
const RING = 215;
/** A touch that starts at least this far out belongs to the dial. */
const RIM = 180;
/** Closer to the center than this, an angle is too coarse to follow. */
const TURN_MIN = 90;
/** How far past the midpoint between two markers a finger goes to change, in markers. */
const HOLD = 0.12;

export const onRim = (x: number, y: number): boolean => (x - CENTER) ** 2 + (y - CENTER) ** 2 >= RIM * RIM;

/** The marker a finger at `x`, `y` selects while `selected` is. */
export function markerAt(x: number, y: number, count: number, selected: number): number {
  const dx = x - CENTER;
  const dy = y - CENTER;
  if (dx * dx + dy * dy < TURN_MIN * TURN_MIN) return selected;
  const at = (((Math.atan2(dx, -dy) / (2 * Math.PI)) * count) + count) % count;
  const away = Math.abs(((at - selected + count * 1.5) % count) - count / 2);
  return away < 0.5 + HOLD ? selected : Math.round(at) % count;
}

/** The markers as points, the selected one larger and brighter. */
export function dialPoints(count: number, selected: number, touched: boolean): Int32Array {
  const words = new Int32Array(count * 2);
  for (let i = 0; i < count; i++) {
    const angle = (i / count) * 2 * Math.PI;
    const x = Math.round(CENTER + RING * Math.sin(angle)) - CELL / 2;
    const y = Math.round(CENTER - RING * Math.cos(angle)) - CELL / 2;
    words[i * 2] = (x & 0xffff) | (y << 16);
    words[i * 2 + 1] = i === selected ? disc(6.5, 1) : disc(touched ? 4 : 3, touched ? 0.6 : 0.35);
  }
  return words;
}
