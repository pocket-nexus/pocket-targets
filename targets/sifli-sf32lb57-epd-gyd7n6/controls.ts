// Board functions for applications on the SF32LB57 e-paper board. They need
// `sifliSf32lb57EpdGyd7n6Controls` in `compose({ modules })`; without it, and on
// other hosts, they do nothing.
interface Controls {
  frontlight(percent: number, tone: number): boolean;
  refresh(): void;
  milliseconds(): number;
  scrollInterval?(ms: number, lightText: boolean): void;
}

const controls = (): Controls | undefined => (globalThis as { epaper?: Controls }).epaper;

const TONES = { mixed: 0, cool: 1, warm: 2 } as const;
export type FrontlightTone = keyof typeof TONES;

/**
 * Set the frontlight, 0 (off) to 100. Equal steps look equal, and the three
 * tones are equally bright. False when there is no light.
 */
export function setFrontlight(percent: number, tone: FrontlightTone = "mixed"): boolean {
  return controls()?.frontlight(Math.max(0, Math.min(100, Math.round(percent))), TONES[tone]) ?? false;
}

/** Drive every pixel through the panel's full waveform, about 0.6 s: clears ghosting. */
export function refreshPanel(): void {
  controls()?.refresh();
}

/** Space retained vertical moves and optionally ease new strokes into black. */
export function setScrollInterval(ms: number, { lightText = false } = {}): void {
  controls()?.scrollInterval?.(Math.min(1000, Math.max(0, Math.round(ms))), lightText);
}

/**
 * Milliseconds since power-on, for what has to keep time with something outside
 * the application: after a stall of more than 0.5 s the host drops the frames it
 * is late for. Undefined without the module.
 */
export function milliseconds(): number | undefined {
  return controls()?.milliseconds();
}
