// The marks every orb is drawn with: discs by radius and brightness, and the
// short strokes the `connecting` edges are made of. One atlas holds them all,
// so an orb is one `setPoints` call. The app draws white on black, which makes
// a mark's coverage its brightness and the paint order irrelevant.
import { loadPointAtlas, type PointAtlas } from "@pocketjs/framework/points";

/** Side of an atlas cell in pixels. */
export const CELL = 14;
/** The font slot that holds the marks; the app has no text in it. */
const SLOT = 63;

const RADII = 13;
const RADIUS_MIN = 0.7;
const RADIUS_STEP = 0.5;
const SHADES = 10;
const DISCS = RADII * SHADES;

/** Stroke directions over half a turn. */
export const STROKE_DIRS = 32;
const STROKE_SHADES = 5;
/** Length of a stroke along its direction, in pixels. */
export const STROKE_LENGTH = 11;
const STROKE_HALF_WIDTH = 1.2;
const STROKE_SHADE_STEP = 0.08;

const clamp = (value: number, low: number, high: number): number => Math.max(low, Math.min(high, value));

/** The disc nearest to `radius` pixels and `shade` 0..1. */
export function disc(radius: number, shade: number): number {
  const r = clamp(Math.round((radius - RADIUS_MIN) / RADIUS_STEP), 0, RADII - 1);
  const s = clamp(Math.round(shade * SHADES), 1, SHADES) - 1;
  return r * SHADES + s;
}

/** The first of `STROKE_DIRS` strokes of `shade` 0..1, or -1 when it is too dim to draw. */
export function stroke(shade: number): number {
  const s = Math.min(STROKE_SHADES, Math.round(shade / STROKE_SHADE_STEP));
  return s < 1 ? -1 : DISCS + (s - 1) * STROKE_DIRS;
}

export function loadInk(): PointAtlas {
  const size = CELL * CELL;
  const coverage = new Uint8Array((DISCS + STROKE_SHADES * STROKE_DIRS) * size);
  const center = (CELL - 1) / 2;
  const mask = new Uint8Array(size);
  const write = (cell: number, shade: number) => {
    for (let i = 0; i < size; i++) coverage[cell * size + i] = (mask[i]! * shade) >> 8;
  };
  for (let r = 0; r < RADII; r++) {
    const radius = RADIUS_MIN + r * RADIUS_STEP;
    for (let i = 0; i < size; i++) {
      const dx = (i % CELL) - center;
      const dy = ((i / CELL) | 0) - center;
      mask[i] = Math.round(255 * clamp(radius + 0.5 - Math.sqrt(dx * dx + dy * dy), 0, 1));
    }
    for (let s = 0; s < SHADES; s++) write(r * SHADES + s, Math.round(((s + 1) / SHADES) * 256));
  }
  for (let d = 0; d < STROKE_DIRS; d++) {
    const cos = Math.cos((d / STROKE_DIRS) * Math.PI);
    const sin = Math.sin((d / STROKE_DIRS) * Math.PI);
    for (let i = 0; i < size; i++) {
      const dx = (i % CELL) - center;
      const dy = ((i / CELL) | 0) - center;
      const along = clamp(STROKE_LENGTH / 2 + 0.5 - Math.abs(dx * cos + dy * sin), 0, 1);
      const across = clamp(STROKE_HALF_WIDTH + 0.5 - Math.abs(dy * cos - dx * sin), 0, 1);
      mask[i] = Math.round(255 * along * across);
    }
    for (let s = 0; s < STROKE_SHADES; s++) {
      write(DISCS + s * STROKE_DIRS + d, Math.round((s + 1) * STROKE_SHADE_STEP * 256));
    }
  }
  return loadPointAtlas(SLOT, CELL, CELL, coverage);
}
