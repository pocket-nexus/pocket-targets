import { defineUnitDriver, glyph, write } from "@pocketjs/targets/drivers/unit";

const W = 128, H = 64;

/** 128 x 64 white dots (SH1107). Drawing changes a picture in memory; the parts that changed go out a moment later. */
export const oled = defineUnitDriver({
  id: "m5stack.oled", title: "Unit OLED", signal: "i2c", addresses: [0x3c],
  state: {},
  methods: {
    clear: [],
    /** size 1 is 6 x 8 dots a letter, 2 is 12 x 16 */
    text: ["x:i32", "y:i32", "size:u32", "text:string"],
    fill: ["x:i32", "y:i32", "width:i32", "height:i32", "lit:bool"],
    /** a frame, filled from the left by value (0 to 1) */
    bar: ["x:i32", "y:i32", "width:i32", "height:i32", "value:f32"],
    /** 0 to 255 */
    contrast: ["level:u32"],
  },
  start(port) {
    const chip = port.i2c();
    // The panel stands upright: 64 dots wide and 128 high, in 16 pages of 8 rows. We look at it lying on its side.
    const pages = Array.from({ length: 16 }, () => new Uint8Array(64));
    const dirty = new Set<number>();
    let level = 0x60;
    function dot(x: number, y: number, lit: boolean) {
      if (x < 0 || y < 0 || x >= W || y >= H) return;
      const row = W - 1 - x, page = pages[row >> 3]!, bit = 1 << (row & 7);
      const next = lit ? page[y]! | bit : page[y]! & ~bit;
      if (next !== page[y]) { page[y] = next; dirty.add(row >> 3); }
    }
    function fill(x: number, y: number, w: number, h: number, lit: boolean) {
      const right = Math.min(W, x + w), bottom = Math.min(H, y + h);
      for (let i = Math.max(0, x); i < right; i++) for (let j = Math.max(0, y); j < bottom; j++) dot(i, j, lit);
    }
    return {
      every: 40,
      async begin() {
        // Off, page by page, clock, 128 rows, voltage, directions, contrast, on.
        await chip.run(write(0x00, 0xae, 0x20, 0xdc, 0x00, 0xd5, 0x50, 0xa8, 0x7f, 0xd3, 0x00, 0xad, 0x8b, 0xa0, 0xc0, 0xd9, 0x20, 0xdb, 0x35, 0xa4, 0xa6, 0x81, level, 0xaf));
        for (let i = 0; i < 16; i++) dirty.add(i); // its memory is full of noise
      },
      async poll() {
        const now = [...dirty].slice(0, 6);
        if (!now.length) { if (!(await chip.probe())) throw new Error("no answer"); return; }
        for (const page of now) dirty.delete(page);
        // 0x00 starts commands (page, column 32), 0x40 starts dots.
        await chip.run(...now.flatMap((page) => [write(0x00, 0xb0 | page, 0x12, 0x00), write(0x40, ...pages[page]!)]));
      },
      methods: {
        clear: () => fill(0, 0, W, H, false),
        text(x, y, size, text) {
          const s = Math.max(1, size);
          for (const char of text) {
            const columns = [...glyph(char), 0];
            columns.forEach((bits, i) => { for (let row = 0; row < 8; row++) fill(x + i * s, y + row * s, s, s, ((bits >> row) & 1) === 1); });
            x += 6 * s;
          }
        },
        fill,
        bar(x, y, w, h, value) {
          const full = Math.round(Math.min(1, Math.max(0, value)) * (w - 4));
          fill(x, y, w, h, true);
          fill(x + 1, y + 1, w - 2, h - 2, false);
          fill(x + 2, y + 2, full, h - 4, true);
        },
        async contrast(value) { level = Math.min(255, value); await chip.run(write(0x00, 0x81, level)); },
      },
    };
  },
});
export default oled;
