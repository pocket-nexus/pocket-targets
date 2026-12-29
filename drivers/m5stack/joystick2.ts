import { defineUnitDriver, receive, write } from "@pocketjs/targets/drivers/unit";

const REST = 0.05; // a stick never comes back to exactly the middle

/** A thumb stick with a button under it and a light. */
export const joystick2 = defineUnitDriver({
  id: "m5stack.joystick2", title: "Unit Joystick2", signal: "i2c", addresses: [0x63],
  state: { /** -1 left, 1 right */ x: "f32", /** -1 down, 1 up */ y: "f32", pressed: "bool" },
  events: { press: "void", release: "void" },
  methods: { light: ["rgb:u32"] },
  start(port, ctx) {
    const chip = port.i2c();
    let down = false, colour = 0;
    const show = () => chip.write(0x30, colour & 255, (colour >> 8) & 255, colour >> 16);
    const axis = (lo: number, hi: number) => {
      const v = ((lo | (hi << 8)) - 32768) / 32768, far = Math.abs(v);
      return far < REST ? 0 : Math.sign(v) * Math.min(1, (far - REST) / (1 - REST));
    };
    return {
      every: 20,
      begin: show,
      async poll() {
        const b = await chip.run(write(0x00), receive(4), write(0x20), receive(1));
        ctx.set("x", axis(b[0]!, b[1]!));
        ctx.set("y", axis(b[2]!, b[3]!));
        const now = b[4] === 0;
        if (now !== down) { down = now; ctx.set("pressed", now); ctx.emit(now ? "press" : "release"); }
      },
      methods: { light(rgb) { colour = rgb & 0xffffff; return show(); } },
    };
  },
});
export default joystick2;
