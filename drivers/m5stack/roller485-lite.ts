import { defineUnitDriver, receive, write } from "@pocketjs/targets/drivers/unit";

const SPEED = 1, POSITION = 2, CURRENT = 3;
/** All its numbers are whole hundredths in four bytes. */
const i32 = (v: number) => { const n = Math.round(v * 100); return [n & 255, (n >> 8) & 255, (n >> 16) & 255, (n >> 24) & 255]; };
const LIMIT = i32(350); // milliampere; more than the 5 V of a Grove port gives is of no use

/** A brushless motor that knows where it is: it holds a speed, an angle or a force. */
export const roller485 = defineUnitDriver({
  id: "m5stack.roller485", title: "Unit Roller485 Lite", signal: "i2c", addresses: [0x64],
  state: {
    /** turns a minute */ rpm: "f32", /** degrees since it got power, over any number of turns */ position: "f32", /** mA */ current: "f32",
    volts: "f32", /** °C */ temperature: "f32", /** it is held fast and gave up */ stalled: "bool",
  },
  methods: { spin: ["rpm:f32"], moveTo: ["degrees:f32"], push: ["milliamps:f32"], stop: [], light: ["rgb:u32"] },
  start(port, ctx) {
    const chip = port.i2c();
    let mode = 0, target = 0, colour = 0;
    const colours = () => write(0x30, colour & 255, (colour >> 8) & 255, colour >> 16, 1);
    async function apply() {
      if (!mode) { await chip.write(0x00, 0); return; }
      const goal = mode === SPEED ? write(0x40, ...i32(target)) : mode === POSITION ? write(0x80, ...i32(target)) : write(0xb0, ...i32(target));
      await chip.run(write(0x01, mode), write(mode === POSITION ? 0x20 : 0x50, ...LIMIT), goal, write(0x00, 1));
    }
    const command = (m: number, value: number) => { mode = m; target = value; return apply(); };
    return {
      every: 50,
      async begin() { if (colour) await chip.run(colours()); await apply(); },
      async poll() {
        const b = await chip.run(write(0x0c), receive(2), write(0x34), receive(4), write(0x38), receive(4), write(0x60), receive(4), write(0x90), receive(4), write(0xc0), receive(4));
        const view = new DataView(b.buffer, b.byteOffset), at = (i: number) => view.getInt32(2 + 4 * i, true);
        ctx.set("stalled", (b[1]! & 2) !== 0);
        ctx.set("volts", at(0) / 100);
        ctx.set("temperature", at(1)); // the only one in whole units
        ctx.set("rpm", at(2) / 100); ctx.set("position", at(3) / 100); ctx.set("current", at(4) / 100);
      },
      methods: {
        spin: (rpm) => command(SPEED, rpm),
        moveTo: (degrees) => command(POSITION, degrees),
        push: (milliamps) => command(CURRENT, milliamps),
        stop: () => command(0, 0),
        async light(rgb) { colour = rgb & 0xffffff; await chip.run(colours()); },
      },
    };
  },
});
export default roller485;
