// The nine states of thinking-orbs 0.3.2 (MIT, Copyright (c) 2026 Jakub
// Antalik, https://github.com/Jakubantalik/Libraries.dev, commit 3ea7a872,
// packages/thinking-orbs/src/engine), with the counts, sizes and speeds of its
// 64 px presets.
//
// The geometry is rewritten for QuickJS on the ESP32-S3, which has no
// double-precision FPU: per-frame values are numbers, per-dot arithmetic is
// 32-bit integer. Angles are 4096ths of a turn into one sine table. A dot's
// radius and brightness depend on its depth and one more value of the state,
// so upstream's formulas fill a table of atlas cells when the orb is created.
//
// A call costs QuickJS about as much as the arithmetic of a dot, so the loops
// over dots spell out two things. A position is `origin + x - (y << 16)`: the
// packed corner of a cell at the center, plus an offset right and up; both
// halves stay positive on the screen, so neither borrows from the other. A
// column of a cell table is `(depth + NEAR) >> DEPTH_SHIFT` for a depth in Q24.
import { CELL, disc, stroke, STROKE_DIRS, STROKE_LENGTH } from "./ink.ts";

export interface Orb {
  /** Two words per mark, as `setPoints` takes them. */
  readonly words: Int32Array;
  /**
   * Writes every mark at `t` seconds, the state's speed applied; returns how
   * many. The app moves the marks of the last frame, so none may be kept.
   */
  frame(t: number): number;
}

export interface OrbState {
  readonly name: string;
  readonly speed: number;
  create(centerX: number, centerY: number, size: number): Orb;
}

const TAU = 2 * Math.PI;
const TURN = 4096;
const QUARTER = TURN / 4;
const MASK = TURN - 1;
/** Sine and unit vectors are Q12. */
const ONE = 4096;

const SIN = new Int16Array(TURN + QUARTER); // cos(a) = SIN[a + QUARTER]
for (let i = 0; i <= QUARTER; i++) {
  const value = Math.round(Math.sin((i / TURN) * TAU) * ONE);
  SIN[i] = SIN[2 * QUARTER - i] = value;
  SIN[2 * QUARTER + i] = -value;
  SIN[(4 * QUARTER - i) & MASK] = i === 0 ? 0 : -value;
  SIN[TURN + i - (i === QUARTER ? 1 : 0)] = value;
}

/** Radians to table steps, wrapped. */
const steps = (radians: number): number => Math.round((radians / TAU) * TURN) & MASK;
const frac = (x: number): number => x - Math.floor(x);
const lerp = (a: number, b: number, f: number): number => a + (b - a) * f;

/** Upstream's deterministic hash in [0, 1). */
function hash(a: number, b: number): number {
  return frac(Math.sin(a * 12.9898 + b * 78.233) * 43758.5453);
}

/** Upstream's stable directions on a unit sphere (Fibonacci lattice). */
function fibDir(i: number, n: number): [number, number, number] {
  const y = 1 - (2 * (i + 0.5)) / n;
  const rad = Math.sqrt(1 - y * y);
  const a = i * Math.PI * (3 - Math.sqrt(5));
  return [rad * Math.cos(a), y, rad * Math.sin(a)];
}

/** Upstream's radii are for a 300 px frame; the 64 px presets scale them by this. */
const RADIUS_SCALE = (64 / 300) ** 0.6;

/** Depths -1..1 in Q24 fall in columns 1..65; one more on each side takes the rounding. */
const DEPTH_SHIFT = 19;
const NEAR = (1 << 24) + (1 << DEPTH_SHIFT);
const DEPTHS = 67;

/** Cells for one row of depths. `radius` and `white` are upstream's, `alpha` its opacity. */
type Shade = (depth: number) => { radius: number; white: number; alpha?: number };

function shadeRow(cells: Uint16Array, row: number, size: number, shade: Shade): void {
  const scale = (size / 64) * RADIUS_SCALE;
  for (let i = 0; i < DEPTHS; i++) {
    const { radius, white, alpha = 1 } = shade(Math.max(0, Math.min(1, (i - 0.5) / 64)));
    const ink = 1 - Math.max(0, Math.min(1, white));
    cells[row * DEPTHS + i] = disc(Math.max(0.3 * (size / 64), radius * scale), ink * alpha);
  }
}

function shadeTable(size: number, rows: number, shade: (row: number, depth: number) => ReturnType<Shade>): Uint16Array {
  const cells = new Uint16Array(rows * DEPTHS);
  for (let row = 0; row < rows; row++) shadeRow(cells, row, size, (depth) => shade(row, depth));
  return cells;
}

/** Rings of latitude: per dot its longitude, per ring where its dots end. */
function lattice(rings: number, density: number) {
  const lons: number[] = [];
  const ends: number[] = [];
  const lats: number[] = [];
  for (let ring = 0; ring <= rings; ring++) {
    const lat = -Math.PI / 2 + (ring / rings) * Math.PI;
    const count = Math.max(1, Math.round(Math.cos(lat) * density));
    for (let i = 0; i < count; i++) lons.push(steps((i / count) * TAU));
    lats.push(lat);
    ends.push(lons.length);
  }
  return { lons: Int16Array.from(lons), ends, lats };
}

/** The corner of a cell centered on a point of the screen. */
const cornerAt = (x: number, y: number): number => ((y - CELL / 2) << 16) + x - CELL / 2;
/** Half a pixel for sums that are shifted down to whole ones. */
const HALF_12 = 1 << 11;
const HALF_16 = 1 << 15;
const HALF_20 = 1 << 19;

/** Fixed points on a sphere of radius `radius`, turned by a yaw: the ghost spheres. */
function ghostSphere(count: number, size: number, radius: number, tilt: number, origin: number) {
  const dirs = Array.from({ length: count }, (_, i) => fibDir(i, count));
  const lons = Int16Array.from(dirs, ([x, , z]) => steps(Math.atan2(z, x)));
  const rims = Int16Array.from(dirs, ([, y]) => Math.round(Math.sqrt(1 - y * y) * ONE));
  const rows = Int32Array.from(dirs, ([, y]) => Math.round(y * Math.cos(tilt) * radius * ONE));
  const depths = Int32Array.from(dirs, ([, y]) => Math.round(y * Math.sin(tilt) * 0x1000000));
  const cells = shadeTable(size, 1, (_, depth) => ({ radius: 0.8, white: 0.78, alpha: 0.1 + 0.22 * depth }));
  const across = Math.round(radius);
  const down = Math.round(Math.sin(tilt) * radius);
  const away = Math.round(Math.cos(tilt) * ONE);
  return (words: Int32Array, yaw: number): number => {
    for (let i = 0, w = 0; i < count; i++) {
      const a = (lons[i]! - yaw) & MASK;
      const rim = rims[i]!;
      const x = (SIN[a + QUARTER]! * rim) >> 12;
      const z = (SIN[a]! * rim) >> 12;
      words[w++] = origin + ((x * across + HALF_12) >> 12) - (((rows[i]! - z * down + HALF_12) >> 12) << 16);
      words[w++] = cells[((depths[i]! + z * away + NEAR) >> DEPTH_SHIFT)]!;
    }
    return count * 2;
  };
}

// --- working: particles on tilted orbits ---------------------------------

const working: OrbState["create"] = (centerX, centerY, size) => {
  const ORBITS = 12, GHOSTS = 40, PARTICLES = 3, TILT = 0.3;
  const R = (size / 2) * 0.82;
  const origin = cornerAt(centerX, centerY);
  const orbits = Array.from({ length: ORBITS }, (_, orbit) => {
    const h1 = hash(orbit, 1.7), h2 = hash(orbit, 5.2), h3 = hash(orbit, 8.9);
    const theta = h1 * TAU, phi = Math.acos(2 * h2 - 1);
    const nx = Math.sin(phi) * Math.cos(theta), ny = Math.cos(phi), nz = Math.sin(phi) * Math.sin(theta);
    const length = Math.max(1e-6, Math.sqrt(nx * nx + ny * ny));
    const ux = -ny / length, uy = nx / length;
    return {
      radius: R * (0.45 + 0.52 * h1),
      u: [ux, uy, 0] as const,
      v: [-nz * uy, nz * ux, nx * uy - ny * ux] as const,
      speed: (0.25 + 0.55 * h3) * (h3 > 0.5 ? 1 : -1),
      phase: h2 * 6,
    };
  });
  const ghosts = shadeTable(size, 1, (_, depth) => ({ radius: 0.9, white: 0.72, alpha: 0.5 * (0.4 + 0.6 * depth) }));
  const particles = shadeTable(size, 1, (_, depth) => ({ radius: 1.2 + 1.6 * depth, white: 0.3 - 0.22 * depth }));
  const words = new Int32Array(ORBITS * (GHOSTS + PARTICLES) * 2);
  const ct = Math.cos(TILT), st = Math.sin(TILT);
  const GHOST_STEP = TURN / GHOSTS;
  return {
    words,
    frame(t) {
      const c = Math.cos(t * 0.12), s = Math.sin(t * 0.12);
      let w = 0;
      for (const { radius, u, v, speed, phase } of orbits) {
        // The orbit's two axes on the screen; every dot is a mix of them.
        const uz = u[2] * c - u[0] * s, vz = v[2] * c - v[0] * s;
        const ux = Math.round((u[0] * c + u[2] * s) * radius * 16);
        const vx = Math.round((v[0] * c + v[2] * s) * radius * 16);
        const uy = Math.round((u[1] * ct - uz * st) * radius * 16);
        const vy = Math.round((v[1] * ct - vz * st) * radius * 16);
        const ud = Math.round((u[1] * st + uz * ct) * ONE);
        const vd = Math.round((v[1] * st + vz * ct) * ONE);
        // Dots half an orbit apart mirror each other through the center.
        for (let k = 0; k < GHOSTS / 2; k++) {
          const a = Math.round(k * GHOST_STEP);
          const cos = SIN[a + QUARTER]!, sin = SIN[a]!;
          const x = (cos * ux + sin * vx + HALF_16) >> 16;
          const y = (cos * uy + sin * vy + HALF_16) >> 16;
          const depth = cos * ud + sin * vd;
          words[w++] = origin + x - (y << 16);
          words[w++] = ghosts[((depth + NEAR) >> DEPTH_SHIFT)]!;
          words[w++] = origin - x + (y << 16);
          words[w++] = ghosts[((-depth + NEAR) >> DEPTH_SHIFT)]!;
        }
        for (let m = 0; m < PARTICLES; m++) {
          const a = steps(t * speed + (m / PARTICLES) * TAU + phase);
          const cos = SIN[a + QUARTER]!, sin = SIN[a]!;
          words[w++] = origin + ((cos * ux + sin * vx + HALF_16) >> 16) - (((cos * uy + sin * vy + HALF_16) >> 16) << 16);
          words[w++] = particles[((cos * ud + sin * vd + NEAR) >> DEPTH_SHIFT)]!;
        }
      }
      return w >> 1;
    },
  };
};

// --- searching: a scan meridian sweeps a globe ----------------------------

const searching: OrbState["create"] = (centerX, centerY, size) => {
  const SPIN = 0.5, SCAN = (1.7 - SPIN) * 4.08, DIM = 0.45, BOOSTS = 8;
  const { lons, ends, lats } = lattice(11, 29);
  const R = (size / 2) * 0.82;
  const origin = cornerAt(centerX, centerY);
  const cells = shadeTable(size, BOOSTS, (row, depth) => {
    const boost = (row / (BOOSTS - 1)) * Math.max(0, 2 * depth - 1);
    return {
      radius: 0.69 + 1.955 * depth + boost,
      white: 0.62 - 0.54 * depth,
      alpha: DIM + (1 - DIM) * Math.min(1, boost),
    };
  });
  // Table row by the angle to the meridian, in 128ths of a turn.
  const boosts = Int16Array.from({ length: 128 }, (_, i) => {
    const d = ((i > 64 ? i - 128 : i) / 128) * TAU;
    return Math.round(Math.exp(-(d * d) / 0.18) * (BOOSTS - 1)) * DEPTHS;
  });
  const words = new Int32Array(lons.length * 2);
  return {
    words,
    frame(t) {
      const tilt = 0.4 + 0.06 * Math.sin(t * 0.35);
      const st = Math.sin(tilt), ct = Math.cos(tilt);
      const yaw = steps(t * SPIN), scan = steps(t * SCAN);
      let i = 0, w = 0;
      for (let ring = 0; ring < ends.length; ring++) {
        const rim = Math.cos(lats[ring]!), height = Math.sin(lats[ring]!);
        const across = Math.round(rim * R * 256);
        const down = Math.round(rim * st * R * 256);
        const away = Math.round(rim * ct * ONE);
        const row = Math.round(height * ct * R * 0x100000) + HALF_20;
        const base = Math.round(height * st * 0x1000000);
        for (const end = ends[ring]!; i < end; i++) {
          const lon = lons[i]!;
          const a = (lon - yaw) & MASK;
          const z = SIN[a]!;
          words[w++] = origin + ((SIN[a + QUARTER]! * across + HALF_20) >> 20) - (((row - z * down) >> 20) << 16);
          words[w++] = cells[boosts[((lon - scan) & MASK) >> 5]! + ((base + z * away + NEAR) >> DEPTH_SHIFT)]!;
        }
      }
      return w >> 1;
    },
  };
};

// --- solving: bands turn by quarters, then click back ----------------------

const solving: OrbState["create"] = (centerX, centerY, size) => {
  const MOVES = 14, SLOT = 0.42, REST = 1.2;
  const { lons, ends, lats } = lattice(9, 24);
  const count = lons.length;
  const R = (size / 2) * 0.82;
  const origin = cornerAt(centerX, centerY);
  const cells = shadeTable(size, 2, (active, depth) => ({
    radius: 0.63 + 1.785 * depth + active * 0.315,
    white: 0.62 - 0.54 * depth - active * 0.14,
  }));
  const moves = Array.from({ length: MOVES }, (_, i) => {
    const low = Math.round((-1 + 0.5 * Math.min(3, Math.floor(hash(i, 5.9) * 4))) * ONE);
    return {
      axis: Math.min(2, Math.floor(hash(i, 2.3) * 3)),
      low,
      high: low + ONE / 2,
      turn: hash(i, 7.7) < 0.5 ? 1 : -1,
    };
  });
  // Coordinates x, y, z per dot after the first `applied` moves.
  const at = new Int16Array(count * 3);
  for (let i = 0, ring = 0; i < count; i++) {
    while (i >= ends[ring]!) ring++;
    const rim = Math.cos(lats[ring]!), lon = (lons[i]! / TURN) * TAU;
    // Truncated: a dot on the edge of a band belongs to the side of the center.
    at[i * 3] = Math.trunc(rim * Math.cos(lon) * ONE);
    at[i * 3 + 1] = Math.trunc(Math.sin(lats[ring]!) * ONE);
    at[i * 3 + 2] = Math.trunc(rim * Math.sin(lon) * ONE);
  }
  let applied = 0;
  /** Turns one band by a quarter, forward or back: a swap of two coordinates. */
  const quarter = (move: (typeof moves)[number], turn: number) => {
    const p = (move.axis + 1) % 3, q = (move.axis + 2) % 3;
    for (let i = 0; i < at.length; i += 3) {
      const along = at[i + move.axis]!;
      if (along < move.low || along >= move.high) continue;
      const a = at[i + p]!, b = at[i + q]!;
      at[i + p] = -b * turn;
      at[i + q] = a * turn;
    }
  };
  const words = new Int32Array(count * 2);
  return {
    words,
    frame(t) {
      const cycle = t % (2 * MOVES * SLOT + REST);
      const slot = Math.floor(cycle / SLOT);
      let active = -1, amount = 0;
      if (slot < 2 * MOVES) {
        const eased = 1 - (1 - Math.min(1, (cycle - slot * SLOT) / SLOT / 0.7)) ** 3;
        active = slot < MOVES ? slot : 2 * MOVES - 1 - slot;
        amount = slot < MOVES ? eased : 1 - eased;
      }
      const target = Math.max(0, active);
      for (; applied < target; applied++) quarter(moves[applied]!, moves[applied]!.turn);
      for (; applied > target; applied--) quarter(moves[applied - 1]!, -moves[applied - 1]!.turn);

      const move = active < 0 ? undefined : moves[active]!;
      const axis = move ? move.axis : 0, low = move ? move.low : ONE * 2, high = move ? move.high : ONE * 2;
      const p = (axis + 1) % 3, q = (axis + 2) % 3;
      const angle = move ? steps(move.turn * amount * (Math.PI / 2)) : 0;
      const ca = SIN[angle + QUARTER]!, sa = SIN[angle]!;
      const point = [0, 0, 0];

      const tilt = 0.35 + 0.1 * Math.sin(t * 0.9), yaw = t * 0.55;
      const cx = Math.round(Math.cos(yaw) * R * 256), sx = Math.round(Math.sin(yaw) * R * 256);
      const cz = Math.round(Math.cos(yaw) * ONE), sz = Math.round(Math.sin(yaw) * ONE);
      const upright = Math.round(Math.cos(tilt) * R * 256), down = Math.round(Math.sin(tilt) * R * 256);
      const rise = Math.round(Math.sin(tilt) * ONE), away = Math.round(Math.cos(tilt) * ONE);
      for (let i = 0, w = 0; w < words.length; i += 3) {
        let x = at[i]!, y = at[i + 1]!, z = at[i + 2]!, row = 0;
        const along = axis === 0 ? x : axis === 1 ? y : z;
        if (along >= low && along < high) {
          row = DEPTHS;
          const a = at[i + p]!, b = at[i + q]!;
          point[axis] = along;
          point[p] = (a * ca - b * sa) >> 12;
          point[q] = (a * sa + b * ca) >> 12;
          x = point[0]!;
          y = point[1]!;
          z = point[2]!;
        }
        const z1 = (z * cz - x * sz) >> 12;
        words[w++] = origin + ((x * cx + z * sx + HALF_20) >> 20) - (((y * upright - z1 * down + HALF_20) >> 20) << 16);
        words[w++] = cells[row + ((y * rise + z1 * away + NEAR) >> DEPTH_SHIFT)]!;
      }
      return count;
    },
  };
};

// --- listening: a waveform rolls through the rings --------------------------

const listening: OrbState["create"] = (centerX, centerY, size) => {
  const TILT = 0.38, CRESTS = 8;
  const { lons, ends, lats } = lattice(9, 23);
  const R = (size / 2) * 0.874;
  const origin = cornerAt(centerX, centerY);
  const cells = shadeTable(size, CRESTS, (row, depth) => {
    const crest = row / (CRESTS - 1);
    return { radius: (0.6 + 1.7 * depth) * (1 + 0.4 * crest), white: 0.66 - 0.56 * depth - 0.1 * crest };
  });
  const words = new Int32Array(lons.length * 2);
  const st = Math.sin(TILT), ct = Math.cos(TILT);
  return {
    words,
    frame(t) {
      const yaw = steps(t * 0.18);
      let i = 0, w = 0;
      for (let ring = 0; ring < ends.length; ring++) {
        const wave = 0.62 * Math.sin(t * 2.1 - ring * 0.52) + 0.38 * Math.sin(t * 1.27 + ring * 0.83);
        const swell = 0.88 + 0.105 * wave;
        const rim = Math.cos(lats[ring]!) * swell, height = Math.sin(lats[ring]!) * swell;
        const across = Math.round(rim * R * 256);
        const down = Math.round(rim * st * R * 256);
        const away = Math.round(rim * ct * ONE);
        const row = Math.round(height * ct * R * 0x100000) + HALF_20;
        const base = Math.round(height * st * 0x1000000);
        const crest = Math.round(Math.max(0, wave) * (CRESTS - 1)) * DEPTHS;
        for (const end = ends[ring]!; i < end; i++) {
          const a = (lons[i]! - yaw) & MASK;
          const z = SIN[a]!;
          words[w++] = origin + ((SIN[a + QUARTER]! * across + HALF_20) >> 20) - (((row - z * down) >> 20) << 16);
          words[w++] = cells[crest + ((base + z * away + NEAR) >> DEPTH_SHIFT)]!;
        }
      }
      return w >> 1;
    },
  };
};

// --- connecting: a constellation wires itself --------------------------------

const connecting: OrbState["create"] = (centerX, centerY, size) => {
  const NODES = 41, SIGNALS = 7, REACH = 0.72, TILT = 0.32;
  const NODE_R = 1.33, NODE_DEPTH = 1.71, MAX_STROKES = 512;
  /**
   * Pairs tested per frame for coming near. They are followed from NEARBY
   * times the reach on, so an edge that forms is known before it shows.
   */
  const PAIRS_PER_FRAME = 82, NEARBY = 1.25;
  const R = (size / 2) * 0.8;
  const origin = cornerAt(centerX, centerY);
  const dirs = Array.from({ length: NODES }, (_, i) => fibDir(i, NODES));
  const pulses = 4;
  const nodeCells = shadeTable(size, pulses, (row, depth) => ({
    radius: (NODE_R + NODE_DEPTH * depth) * (0.75 + (0.5 * row) / (pulses - 1)),
    white: 0.55 - 0.45 * depth,
  }));
  const signalCells = shadeTable(size, 1, (_, depth) => ({
    radius: NODE_R * 1.5 + NODE_DEPTH * depth,
    white: 0.05,
    alpha: 0.5 + 0.5 * depth,
  }));

  // The wander: value noise along time per node and axis. Its two samples
  // change when time enters the next noise cell; between them it is a blend.
  const axes = [
    { rate: 0.24, scale: 0.31, offset: 9 },
    { rate: 0.21, scale: 0.53, offset: 27 },
    { rate: 0.27, scale: 0.77, offset: 55 },
  ].map(({ rate, scale, offset }, axis) => ({
    rate,
    home: Int16Array.from(dirs, (dir) => Math.round(dir[axis]! * ONE)),
    cell: -2,
    from: new Int16Array(NODES),
    to: new Int16Array(NODES),
    sample(row: number, into: Int16Array) {
      for (let i = 0; i < NODES; i++) {
        const x = i * scale + offset, xi = Math.floor(x), f = x - xi;
        const value = lerp(hash(xi, row), hash(xi + 1, row), f * f * (3 - 2 * f));
        into[i] = Math.round(0.6 * (value - 0.5) * ONE);
      }
    },
  }));
  // 1 / length in Q12, by squared length in Q24 >> 14.
  const inverse = Int32Array.from({ length: 3072 }, (_, i) => Math.round(ONE / Math.sqrt((i + 0.5) / 1024)));
  const px = new Int32Array(NODES), py = new Int32Array(NODES), pz = new Int32Array(NODES); // unit sphere, Q12
  const sx = new Int32Array(NODES), sy = new Int32Array(NODES), sd = new Int32Array(NODES); // pixels right and up of the center, depth Q12

  const reach2 = Math.round(REACH * REACH * 0x1000000), nearby2 = Math.round(reach2 * NEARBY * NEARBY);
  // First stroke of an edge, by squared length in 32nds of the reach and depth in 8ths.
  const strokes = Int16Array.from({ length: 32 * 8 }, (_, i) => {
    const near = 1 - Math.sqrt(((i >> 3) + 0.5) / 32);
    return stroke(near * (0.3 + 0.55 * (((i & 7) + 0.5) / 8)) * (1 - 0.42));
  });
  const reachStep = Math.ceil(reach2 / 32);
  const pairs: number[] = [];
  for (let i = 0; i < NODES; i++) for (let j = i + 1; j < NODES; j++) pairs.push((i << 8) | j);
  const linked = new Uint8Array(pairs.length);
  const edges: number[] = [];
  let cursor = 0, primed = false;
  const distance2 = (pair: number): number => {
    const i = pair >> 8, j = pair & 0xff;
    const dx = px[i]! - px[j]!, dy = py[i]! - py[j]!, dz = pz[i]! - pz[j]!;
    return dx * dx + dy * dy + dz * dz;
  };

  const words = new Int32Array((MAX_STROKES + NODES + SIGNALS) * 2);
  const upright = Math.round(Math.cos(TILT) * R * 256), down = Math.round(Math.sin(TILT) * R * 256);
  const rise = Math.round(Math.sin(TILT) * ONE), away = Math.round(Math.cos(TILT) * ONE);
  return {
    words,
    frame(t) {
      const cx = Math.round(Math.cos(t * 0.12) * R * 256), sinX = Math.round(Math.sin(t * 0.12) * R * 256);
      const cz = Math.round(Math.cos(t * 0.12) * ONE), sz = Math.round(Math.sin(t * 0.12) * ONE);
      const blends = axes.map((axis) => {
        const at = t * axis.rate, cell = Math.floor(at), f = at - cell;
        if (cell !== axis.cell) {
          if (cell === axis.cell + 1) [axis.from, axis.to] = [axis.to, axis.from];
          else axis.sample(cell, axis.from);
          axis.sample(cell + 1, axis.to);
          axis.cell = cell;
        }
        return Math.round(f * f * (3 - 2 * f) * ONE);
      });
      const [ax, ay, az] = axes as [(typeof axes)[0], (typeof axes)[0], (typeof axes)[0]];
      const [bx, by, bz] = blends as [number, number, number];
      for (let i = 0; i < NODES; i++) {
        let x = ax.home[i]! + ax.from[i]! + (((ax.to[i]! - ax.from[i]!) * bx) >> 12);
        let y = ay.home[i]! + ay.from[i]! + (((ay.to[i]! - ay.from[i]!) * by) >> 12);
        let z = az.home[i]! + az.from[i]! + (((az.to[i]! - az.from[i]!) * bz) >> 12);
        const scale = inverse[(x * x + y * y + z * z) >> 14]!;
        px[i] = x = (x * scale) >> 12;
        py[i] = y = (y * scale) >> 12;
        pz[i] = z = (z * scale) >> 12;
        const z1 = (z * cz - x * sz) >> 12;
        sx[i] = (x * cx + z * sinX + HALF_20) >> 20;
        sy[i] = (y * upright - z1 * down + HALF_20) >> 20;
        sd[i] = (y * rise + z1 * away) >> 12;
      }

      for (let n = primed ? PAIRS_PER_FRAME : pairs.length; n > 0; n--) {
        if (!linked[cursor] && distance2(pairs[cursor]!) < nearby2) {
          linked[cursor] = 1;
          edges.push(cursor);
        }
        cursor = cursor + 1 === pairs.length ? 0 : cursor + 1;
      }
      primed = true;

      let w = 0;
      const strokesEnd = MAX_STROKES * 2;
      for (let e = edges.length - 1; e >= 0; e--) {
        const pair = pairs[edges[e]!]!;
        const i = pair >> 8, j = pair & 0xff;
        const ex = px[i]! - px[j]!, ey = py[i]! - py[j]!, ez = pz[i]! - pz[j]!;
        const d2 = ex * ex + ey * ey + ez * ez;
        if (d2 >= reach2) {
          if (d2 < nearby2) continue;
          linked[edges[e]!] = 0;
          edges[e] = edges[edges.length - 1]!;
          edges.pop();
          continue;
        }
        const depth = (sd[i]! + sd[j]! + 2 * ONE) >> 11; // 0..8
        const first = strokes[(((d2 / reachStep) | 0) << 3) + (depth > 7 ? 7 : depth)]!;
        if (first < 0) continue;
        const dx = sx[j]! - sx[i]!, dy = sy[j]! - sy[i]!; // up is positive
        const parts = Math.max(1, Math.round(Math.sqrt(dx * dx + dy * dy) / STROKE_LENGTH));
        if (w + parts * 2 > strokesEnd) break;
        const cell = first + (Math.round((Math.atan2(-dy, dx) / Math.PI) * STROKE_DIRS) & (STROKE_DIRS - 1));
        const stepX = Math.round((dx * 256) / parts), stepY = Math.round((dy * 256) / parts);
        let x = (sx[i]! << 8) + (stepX >> 1) + 128, y = (sy[i]! << 8) + (stepY >> 1) + 128;
        for (let k = 0; k < parts; k++) {
          words[w++] = origin + (x >> 8) - ((y >> 8) << 16);
          words[w++] = cell;
          x += stepX;
          y += stepY;
        }
      }
      for (let i = 0; i < NODES; i++) {
        const pulse = (SIN[steps(t * 1.4 + i * 2.7)]! + ONE) * (pulses - 1) + ONE;
        words[w++] = origin + sx[i]! - (sy[i]! << 16);
        words[w++] = nodeCells[(pulse >> 13) * DEPTHS + (((sd[i]! << 12) + NEAR) >> DEPTH_SHIFT)]!;
      }
      for (let s = 0; s < SIGNALS; s++) {
        const at = t * 0.55 + s * 7.31, segment = Math.floor(at), f = at - segment;
        const a = Math.floor(hash(segment, s * 3.1 + 1.7) * NODES);
        const b = Math.floor(hash(segment, s * 5.7 + 4.2) * NODES);
        if (a === b) continue;
        const x = lerp(px[a]!, px[b]!, f), y = lerp(py[a]!, py[b]!, f), z = lerp(pz[a]!, pz[b]!, f);
        const scale = ONE / Math.max(1, Math.sqrt(x * x + y * y + z * z));
        const ux = Math.round(x * scale), uy = Math.round(y * scale), uz = Math.round(z * scale);
        const z1 = (uz * cz - ux * sz) >> 12;
        words[w++] = origin + ((ux * cx + uz * sinX + HALF_20) >> 20) - (((uy * upright - z1 * down + HALF_20) >> 20) << 16);
        words[w++] = signalCells[((uy * rise + z1 * away + NEAR) >> DEPTH_SHIFT)]!;
      }
      return w >> 1;
    },
  };
};

// --- weaving: three strands plait around the sphere ---------------------------

const weaving: OrbState["create"] = (centerX, centerY, size) => {
  const STRANDS = 3, DOTS = 26, TURNS = 3, GHOSTS = 75, TILT = 0.3, FADES = 5;
  const R = (size / 2) * 0.76;
  const origin = cornerAt(centerX, centerY);
  const ghosts = ghostSphere(GHOSTS, size, R, TILT, origin);
  const cells = shadeTable(size, FADES, (row, depth) => ({
    radius: 1.2 + 1.8 * depth,
    white: 0.55 - 0.45 * depth,
    alpha: (row / (FADES - 1)) * (0.45 + 0.55 * depth),
  }));
  // sqrt(1 - u * u) in Q12, by |u| in 256ths.
  const rims = Int16Array.from({ length: 257 }, (_, i) => Math.round(Math.sqrt(1 - (i / 256) ** 2) * ONE));
  const words = new Int32Array((GHOSTS + STRANDS * DOTS) * 2);
  const across = Math.round(R * 16);
  const upright = Math.round(Math.cos(TILT) * R * 16), down = Math.round(Math.sin(TILT) * R * 16);
  const rise = Math.round(Math.sin(TILT) * ONE), away = Math.round(Math.cos(TILT) * ONE);
  return {
    words,
    frame(t) {
      const yaw = steps(t * 0.4);
      let w = ghosts(words, yaw);
      const drift = Math.round(frac(t * 0.045) * TURN), sway = steps(t * 0.8);
      for (let strand = 0; strand < STRANDS; strand++) {
        const phase = Math.round((strand / STRANDS) * TURN);
        for (let i = 0; i < DOTS; i++) {
          // Pole to pole, -0.96..0.96 in Q12.
          const u = (((((Math.round((i * TURN) / DOTS) + drift) & MASK) * 2 - ONE) * 246) / 256) | 0;
          const from = u < 0 ? -u : u;
          const twist = (u * TURNS) >> 1;
          const a = (twist + phase - yaw) & MASK;
          const weave = ONE + ((SIN[(2 * twist + 2 * phase + sway) & MASK]! * 307) >> 12);
          const rim = (rims[from >> 4]! * weave) >> 12;
          const x = (SIN[a + QUARTER]! * rim) >> 12, z = (SIN[a]! * rim) >> 12, y = (u * weave) >> 12;
          const fade = (ONE - from) * 10;
          words[w++] = origin + ((x * across + HALF_16) >> 16) - (((y * upright - z * down + HALF_16) >> 16) << 16);
          words[w++] =
            cells[(fade >= ONE ? FADES - 1 : ((fade * (FADES - 1) + ONE / 2) >> 12)) * DEPTHS + ((y * rise + z * away + NEAR) >> DEPTH_SHIFT)]!;
        }
      }
      return w >> 1;
    },
  };
};

// --- composing: an undulating sash; breathing: the same band face-on -----------

const LANE_GAP = 0.075;
const CAMERA_TILT = 0.3;

/** The two waves along a band, Q12: 0.16 sin(3a - 1.7t + 0.22 lane) + 0.07 sin(5a + 1.1t). */
const WAVE_3 = Math.round(0.16 * ONE);
const WAVE_5 = Math.round(0.07 * ONE);

const composing: OrbState["create"] = (centerX, centerY, size) => {
  const LANES = 12, SEGMENTS = 44, GHOSTS = 38, BAND_TILT = 0.55;
  const R = (size / 2) * 0.78;
  const origin = cornerAt(centerX, centerY);
  const middle = (LANES - 1) / 2;
  const cells = shadeTable(size, LANES, (lane, depth) => {
    const edge = Math.abs(lane - middle) / middle;
    return {
      radius: (0.935 + 1.445 * depth) * (1 - 0.25 * edge),
      white: 0.52 - 0.44 * depth + 0.18 * edge,
      alpha: 0.4 + 0.6 * depth,
    };
  });
  // The band does not turn, so its circle and its normal are fixed on the
  // screen: x is the circle's cosine, y and depth its sine; the normal has no x.
  const tilt = BAND_TILT + CAMERA_TILT;
  // Half a turn along the band negates the circle and, their harmonics being
  // odd, both waves: a dot and its opposite share one evaluation.
  const angles = Int16Array.from({ length: SEGMENTS / 2 }, (_, k) => Math.round((k * TURN) / SEGMENTS));
  const threes = Int16Array.from(angles, (a) => (a * 3) & MASK);
  const xs = Int32Array.from(angles, (a) => Math.round((SIN[a + QUARTER]! / ONE) * R * 256));
  const ys = Int32Array.from(angles, (a) => Math.round((SIN[a]! / ONE) * Math.cos(tilt) * R * 256));
  const zs = Int32Array.from(angles, (a) => Math.round((SIN[a]! / ONE) * Math.sin(tilt) * ONE));
  const normalY = Math.round(-Math.sin(tilt) * R * 256), normalZ = Math.round(Math.cos(tilt) * ONE);
  // 1 / sqrt(1 + off * off) in Q12, by off + 1 in 128ths.
  const inverse = Int16Array.from({ length: 257 }, (_, i) => Math.round(ONE / Math.sqrt(1 + (i / 128 - 1) ** 2)));
  const words = new Int32Array((GHOSTS + LANES * SEGMENTS) * 2);
  const ghosts = new Int32Array(GHOSTS * 2);
  ghostSphere(GHOSTS, size, R, CAMERA_TILT, origin)(ghosts, 0);
  const fives = new Int16Array(angles.length);
  return {
    words,
    frame(t) {
      const roll = steps(-t * 1.7), counter = steps(t * 1.1);
      for (let k = 0; k < fives.length; k++) fives[k] = (SIN[(angles[k]! * 5 + counter) & MASK]! * WAVE_5) >> 12;
      words.set(ghosts);
      let w = ghosts.length;
      for (let lane = 0; lane < LANES; lane++) {
        const offset = Math.round((lane - middle) * LANE_GAP * ONE);
        const phase = roll + steps(lane * 0.22);
        const row = lane * DEPTHS;
        for (let k = 0; k < fives.length; k++) {
          const wave = ((SIN[(threes[k]! + phase) & MASK]! * WAVE_3) >> 12) + fives[k]!;
          const x = xs[k]!, y = ys[k]!, z = zs[k]!;
          let off = offset + wave;
          let scale = inverse[(off + ONE) >> 5]!;
          words[w++] = origin + ((x * scale + HALF_20) >> 20) - ((((y + ((normalY * off) >> 12)) * scale + HALF_20) >> 20) << 16);
          words[w++] = cells[row + (((z + ((normalZ * off) >> 12)) * scale + NEAR) >> DEPTH_SHIFT)]!;
          off = offset - wave;
          scale = inverse[(off + ONE) >> 5]!;
          words[w++] = origin - ((x * scale + HALF_20) >> 20) - ((((((normalY * off) >> 12) - y) * scale + HALF_20) >> 20) << 16);
          words[w++] = cells[row + (((((normalZ * off) >> 12) - z) * scale + NEAR) >> DEPTH_SHIFT)]!;
        }
      }
      return w >> 1;
    },
  };
};

const breathing: OrbState["create"] = (centerX, centerY, size) => {
  const LANES = 11, SEGMENTS = 44, WOBBLE = 0.368;
  const R = (size / 2) * 0.78;
  const base = R / (1 + 0.85 * 0.23 * WOBBLE);
  const origin = cornerAt(centerX, centerY);
  const middle = (LANES - 1) / 2;
  // As in `composing`, a dot and its opposite share one evaluation.
  const angles = Int16Array.from({ length: SEGMENTS / 2 }, (_, k) => Math.round((k * TURN) / SEGMENTS));
  // Face-on, a lane's depth is its offset toward the viewer: one cell per lane.
  // The lanes lie almost on top of each other, and marks in one color add up
  // where upstream's grays cover each other: DIM brings the sum back to them.
  const DIM = 0.5;
  const lanes = Array.from({ length: LANES }, (_, lane) => {
    const offset = (lane - middle) * LANE_GAP, length = Math.sqrt(1 + offset * offset);
    const edge = Math.abs(lane - middle) / middle, depth = ((offset / length) * (base / R) + 1) / 2;
    const cells = new Uint16Array(DEPTHS);
    shadeRow(cells, 0, size, () => ({
      radius: (1.0516 + 1.6252 * depth) * (1 - 0.25 * edge),
      white: 0.52 - 0.44 * depth + 0.18 * edge,
      alpha: (0.4 + 0.6 * depth) * DIM,
    }));
    return { cell: cells[0]!, radius: Math.round((base / length) * 16), phase: steps(lane * 0.22) };
  });
  const amount3 = Math.round(WAVE_3 * WOBBLE), amount5 = Math.round(WAVE_5 * WOBBLE);
  const words = new Int32Array(LANES * SEGMENTS * 2);
  const fives = new Int16Array(angles.length);
  return {
    words,
    frame(t) {
      const roll = steps(-t * 1.7), counter = steps(t * 1.1);
      for (let k = 0; k < fives.length; k++) fives[k] = (SIN[(angles[k]! * 5 + counter) & MASK]! * amount5) >> 12;
      let w = 0;
      for (const { cell, radius, phase } of lanes) {
        const shift = roll + phase;
        for (let k = 0; k < fives.length; k++) {
          const a = angles[k]!, cos = SIN[a + QUARTER]!, sin = SIN[a]!;
          const swell = ((fives[k]! + ((SIN[(a * 3 + shift) & MASK]! * amount3) >> 12)) * radius) >> 12;
          let r = radius + swell;
          words[w++] = origin + ((cos * r + HALF_16) >> 16) - (((sin * r + HALF_16) >> 16) << 16);
          words[w++] = cell;
          r = radius - swell;
          words[w++] = origin - ((cos * r + HALF_16) >> 16) + (((sin * r + HALF_16) >> 16) << 16);
          words[w++] = cell;
        }
      }
      return w >> 1;
    },
  };
};

// --- shaping: a dotted outline morphs circle, triangle, square -------------------

/** Points at equal distances along a closed outline from its top center, clockwise. */
function outline(corners: readonly (readonly [number, number])[], count: number): Float64Array {
  const sides = corners.map(([x, y], i) => {
    const [x2, y2] = corners[(i + 1) % corners.length]!;
    return Math.hypot(x2 - x, y2 - y);
  });
  const total = sides.reduce((sum, side) => sum + side, 0);
  const points = new Float64Array(count * 2);
  for (let i = 0, side = 0, before = 0; i < count; i++) {
    const at = (i / count) * total;
    while (at > before + sides[side]! && side < sides.length - 1) before += sides[side++]!;
    const [x, y] = corners[side]!, [x2, y2] = corners[(side + 1) % corners.length]!;
    const f = (at - before) / sides[side]!;
    points[i * 2] = lerp(x, x2, f);
    points[i * 2 + 1] = lerp(y, y2, f);
  }
  return points;
}

const shaping: OrbState["create"] = (centerX, centerY, size) => {
  const DOTS = 24, SPREAD = 1.45, HOLD = 1.4, MORPH = 0.9, SAMPLES = 160;
  const origin = cornerAt(centerX, centerY);
  const shapes = [
    Float64Array.from({ length: SAMPLES * 2 }, (_, i) => {
      const a = ((i >> 1) / SAMPLES) * TAU;
      return 0.24 * (i & 1 ? -Math.cos(a) : Math.sin(a));
    }),
    outline([[0, -0.26], [0.24, 0.16], [-0.24, 0.16]], SAMPLES),
    outline([[0, -0.2], [0.2, -0.2], [0.2, 0.2], [-0.2, 0.2], [-0.2, -0.2]], SAMPLES),
  ];
  const cell = disc(0.008295 * 1.35 * SPREAD * size, 0.9);
  const words = new Int32Array(DOTS * 2);
  const xs = new Float64Array(DOTS), ys = new Float64Array(DOTS);
  const path = new Float64Array(SAMPLES * 2), lengths = new Float64Array(SAMPLES);
  let shown = -1;
  /** Spaces the dots evenly along the blend of two outlines. */
  const space = (from: Float64Array, to: Float64Array, blend: number) => {
    for (let i = 0; i < path.length; i++) path[i] = (from[i]! + (to[i]! - from[i]!) * blend) * SPREAD * size;
    let total = 0;
    for (let i = 0; i < SAMPLES; i++) {
      const next = i + 1 === SAMPLES ? 0 : i + 1;
      const dx = path[next * 2]! - path[i * 2]!, dy = path[next * 2 + 1]! - path[i * 2 + 1]!;
      total += lengths[i] = Math.sqrt(dx * dx + dy * dy);
    }
    for (let k = 0, i = 0, before = 0; k < DOTS; k++) {
      const at = (k / DOTS) * total;
      while (before + lengths[i]! < at && i < SAMPLES - 1) before += lengths[i++]!;
      const next = i + 1 === SAMPLES ? 0 : i + 1, f = lengths[i]! ? Math.min(1, (at - before) / lengths[i]!) : 0;
      xs[k] = lerp(path[i * 2]!, path[next * 2]!, f);
      ys[k] = lerp(path[i * 2 + 1]!, path[next * 2 + 1]!, f);
    }
  };
  return {
    words,
    frame(t) {
      const cycle = t % ((HOLD + MORPH) * shapes.length);
      const shape = Math.floor(cycle / (HOLD + MORPH));
      const local = cycle - shape * (HOLD + MORPH);
      const f = Math.max(0, (local - HOLD) / MORPH);
      if (f > 0 || shown !== shape) {
        space(shapes[shape]!, shapes[(shape + 1) % shapes.length]!, f * f * (3 - 2 * f));
        shown = f > 0 ? -1 : shape;
      }
      const pulse = 1 + 0.02 * Math.sin(local * 3.1);
      for (let k = 0; k < DOTS; k++) {
        words[k * 2] = origin + Math.round(xs[k]! * pulse) + (Math.round(ys[k]! * pulse) << 16);
        words[k * 2 + 1] = cell;
      }
      return DOTS;
    },
  };
};

/** Upstream's order, names and 64 px speeds. */
export const ORB_STATES: readonly OrbState[] = [
  { name: "Working", speed: 1.885, create: working },
  { name: "Searching", speed: 2.015, create: searching },
  { name: "Solving", speed: 1.82, create: solving },
  { name: "Listening", speed: 4.388, create: listening },
  { name: "Connecting", speed: 3.315, create: connecting },
  { name: "Weaving", speed: 1.625, create: weaving },
  { name: "Composing", speed: 2.34, create: composing },
  { name: "Breathing", speed: 3.24, create: breathing },
  { name: "Shaping", speed: 2.405, create: shaping },
];
