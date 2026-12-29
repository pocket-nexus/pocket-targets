import { defineUnitDriver, receive, write } from "@pocketjs/targets/drivers/unit";

/** An endless knob with 30 clicks a turn, a button in it and two lights. */
export const encoder = defineUnitDriver({
  id: "m5stack.encoder", title: "Unit Encoder", signal: "i2c", addresses: [0x40],
  state: { /** clicks to the right since the start */ position: "i32", pressed: "bool" },
  events: { /** by how many clicks */ turn: "i32", press: "void", release: "void" },
  methods: { /** index 0 is both lights, 1 and 2 are one of them */ light: ["index:u32", "rgb:u32"], /** makes this the position 0 */ zero: [] },
  start(port, ctx) {
    const chip = port.i2c();
    const colours = [0, 0];
    let last: number | undefined, position = 0, down = false;
    const show = (i: number) => chip.write(0x30, i + 1, colours[i]! >> 16, (colours[i]! >> 8) & 255, colours[i]! & 255);
    return {
      every: 20,
      async begin() {
        last = undefined; // its own count starts again when it gets power
        await show(0); await show(1);
      },
      async poll() {
        const b = await chip.run(write(0x10), receive(2), write(0x20), receive(1));
        const count = b[0]! | (b[1]! << 8);
        const by = (((count - (last ?? count)) << 16) >> 16); // the count has 16 bits and runs over
        last = count;
        if (by) { position += by; ctx.set("position", position); ctx.emit("turn", by); }
        const now = b[2] === 0;
        if (now !== down) { down = now; ctx.set("pressed", now); ctx.emit(now ? "press" : "release"); }
      },
      methods: {
        async light(index, rgb) {
          const which = [0, 1].filter((i) => index === 0 || index === i + 1);
          for (const i of which) colours[i] = rgb & 0xffffff;
          await Promise.all(which.map(show));
        },
        zero() { position = 0; ctx.set("position", 0); },
      },
    };
  },
});
export default encoder;
