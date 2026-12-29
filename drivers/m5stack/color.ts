import { defineUnitDriver, read, sleep, write } from "@pocketjs/targets/drivers/unit";

const COMMAND = 0x80, IN_A_ROW = 0x20; // every register number carries the first bit; the second one reads on to the next register

/** The colour of what is held in front of its lamp (TCS3472). */
export const color = defineUnitDriver({
  id: "m5stack.color", title: "Unit Color", signal: "i2c", addresses: [0x29],
  state: { /** 0xRRGGBB */ rgb: "u32", red: "u32", green: "u32", blue: "u32", /** all light together, as counted */ clear: "u32" },
  methods: { /** Takes what lies in front of it now as white. */ balance: [] },
  start(port, ctx) {
    const chip = port.i2c();
    let white = [9000, 8000, 6500]; // counts of red, green and blue from white paper; `balance` replaces them
    let counts = [0, 0, 0];
    return {
      every: 110,
      async begin() {
        const [id] = await chip.read(COMMAND | 0x12);
        if (id !== 0x44 && id !== 0x4d) throw new Error("the chip at 0x29 is no TCS3472");
        await chip.run(write(COMMAND | 0x01, 0xd5), write(COMMAND | 0x0f, 0x01), write(COMMAND | 0x00, 0x01)); // count for 103 ms, times 4, power on
        await sleep(3);
        await chip.write(COMMAND | 0x00, 0x03); // start counting
      },
      async poll() {
        const b = await chip.run(read(COMMAND | 0x13), read(COMMAND | IN_A_ROW | 0x14, 8));
        if (!(b[0]! & 1)) return; // the first count is not finished
        const at = (i: number) => b[1 + 2 * i]! | (b[2 + 2 * i]! << 8);
        counts = [at(1), at(2), at(3)];
        // Light doubles, the eye sees a small step: 1/2.2 is how screens write colours down.
        const [r, g, bl] = counts.map((n, i) => Math.round(255 * Math.min(1, n / white[i]!) ** (1 / 2.2))) as [number, number, number];
        ctx.set("clear", at(0));
        ctx.set("red", r); ctx.set("green", g); ctx.set("blue", bl);
        ctx.set("rgb", (r << 16) | (g << 8) | bl);
      },
      methods: { balance() { white = counts.map((n) => Math.max(1, n)); } },
    };
  },
});
export default color;
