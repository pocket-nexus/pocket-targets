import { defineUnitDriver, glyph, receive, sleep, write, type I2cStep } from "@pocketjs/targets/drivers/unit";

const W = 240, H = 135;
const INK = 0x53, RECT = 0x68, ROTATE = 0x36, BRIGHTNESS = 0x22, FREE = 0x09, ID = 0x04;
const AT_ONCE = 60; // commands in one packet; it can keep up to 255 waiting
interface Mark { x: number; y: number; w: number; h: number; steps: I2cStep[] }

/** 240 x 135 colours. The unit has a processor of its own that takes drawing commands. */
export const lcd = defineUnitDriver({
  id: "m5stack.lcd", title: "Unit LCD", signal: "i2c", addresses: [0x3e],
  state: { /** everything drawn so far is on the glass */ settled: "bool" },
  methods: {
    clear: ["rgb:u32"],
    /** size 1 is 6 x 8 dots a letter, 2 is 12 x 16. The ground behind the letters is painted too. */
    text: ["x:i32", "y:i32", "size:u32", "rgb:u32", "ground:u32", "text:string"],
    fill: ["x:i32", "y:i32", "width:i32", "height:i32", "rgb:u32"],
    /** filled from the left by value (0 to 1) */
    bar: ["x:i32", "y:i32", "width:i32", "height:i32", "value:f32", "rgb:u32", "ground:u32"],
    /** 0 to 255 */
    brightness: ["level:u32"],
  },
  start(port, ctx) {
    const chip = port.i2c();
    // What is on the glass, oldest first. A mark that a later one covers is dropped, so the list stays
    // short, and the whole picture can be drawn again when the unit comes back.
    let marks: Mark[] = [], waiting: Mark[] = [], level = 128;
    const ink = (rgb: number) => write(INK, (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
    function rect(x: number, y: number, w: number, h: number): I2cStep[] {
      const x0 = Math.max(0, x), y0 = Math.max(0, y), x1 = Math.min(W, x + w) - 1, y1 = Math.min(H, y + h) - 1;
      return x1 < x0 || y1 < y0 ? [] : [write(RECT, x0, y0, x1, y1)];
    }
    function draw(x: number, y: number, w: number, h: number, steps: I2cStep[]) {
      const outside = (m: Mark) => m.x < x || m.y < y || m.x + m.w > x + w || m.y + m.h > y + h;
      const mark = { x, y, w, h, steps };
      marks = [...marks.filter(outside), mark];
      waiting = [...waiting.filter(outside), mark];
      ctx.set("settled", false);
    }
    return {
      every: 20,
      async begin() {
        const id = await chip.run(write(ID), receive(4));
        if (id[0] !== 0x77 || id[1] !== 0x89) throw new Error("the chip at 0x3e is no Unit LCD");
        await chip.run(write(ROTATE, 1), write(BRIGHTNESS, level), ink(0), ...rect(0, 0, W, H));
        waiting = [...marks];
      },
      async poll() {
        const now = waiting;
        waiting = [];
        const steps = now.flatMap((m) => m.steps);
        if (!steps.length) { await chip.probe().then((here) => { if (!here) throw new Error("no answer"); }); ctx.set("settled", waiting.length === 0); return; }
        for (let i = 0; i < steps.length; i += AT_ONCE) {
          while ((await chip.run(write(FREE), receive(1)))[0]! < AT_ONCE + 4) await sleep(2); // it draws slower than we send
          await chip.run(...steps.slice(i, i + AT_ONCE));
        }
      },
      methods: {
        clear: (rgb) => draw(0, 0, W, H, [ink(rgb), ...rect(0, 0, W, H)]),
        fill: (x, y, w, h, rgb) => draw(x, y, w, h, [ink(rgb), ...rect(x, y, w, h)]),
        text(x, y, size, rgb, ground, text) {
          const s = Math.max(1, size), w = text.length * 6 * s, h = 8 * s;
          const steps = [ink(ground), ...rect(x, y, w, h), ink(rgb)];
          [...text].forEach((char, n) => glyph(char).forEach((bits, i) => {
            // Every column is a few upright strokes.
            for (let top = 0; top < 8; top++) {
              if (!((bits >> top) & 1)) continue;
              let end = top;
              while ((bits >> (end + 1)) & 1) end++;
              steps.push(...rect(x + (n * 6 + i) * s, y + top * s, s, (end - top + 1) * s));
              top = end;
            }
          }));
          draw(x, y, w, h, steps);
        },
        bar(x, y, w, h, value, rgb, ground) {
          const full = Math.round(Math.min(1, Math.max(0, value)) * w);
          draw(x, y, w, h, [ink(rgb), ...rect(x, y, full, h), ink(ground), ...rect(x + full, y, w - full, h)]);
        },
        async brightness(value) { level = Math.min(255, value); await chip.write(BRIGHTNESS, level); },
      },
    };
  },
});
export default lcd;
