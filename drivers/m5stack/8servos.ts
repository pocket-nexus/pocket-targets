import { defineUnitDriver, receive, write } from "@pocketjs/targets/drivers/unit";

const SERVO = 3; // what a socket can be: 0 input, 1 output, 2 analog, 3 servo, 4 lights, 5 PWM

/** Eight hobby servos. They need their own 5 V on the green terminal. */
export const servos8 = defineUnitDriver({
  id: "m5stack.servos8", title: "Unit 8Servos", signal: "i2c", addresses: [0x25],
  state: { /** degrees, one for each socket */ angles: "f32[]", /** ampere, of all together */ current: "f32" },
  methods: { /** channel 0 to 7, 0 to 180 degrees */ turn: ["channel:u32", "degrees:f32"] },
  start(port, ctx) {
    const chip = port.i2c();
    const angles = Array<number>(8).fill(90), used = new Set<number>(); // a socket is a servo's from its first `turn` on
    ctx.set("angles", [...angles]);
    const waiting = new Set<number>(); let moving = false;
    const move = (i: number) => chip.run(write(0x50 + i, angles[i]!), write(i, SERVO));
    return {
      every: 200,
      async begin() { await chip.read(0xfe); for (const i of used) await move(i); },
      async poll() {
        const b = await chip.run(write(0xa0), receive(4));
        ctx.set("current", new DataView(b.buffer, b.byteOffset).getFloat32(0, true));
      },
      methods: {
        async turn(channel, degrees) {
          if (channel > 7) return;
          angles[channel] = Math.round(Math.min(180, Math.max(0, degrees)));
          used.add(channel);
          ctx.set("angles", [...angles]);
          // Eight arms at 60 frames a second are more than the wire carries: each sends its latest angle when its turn comes.
          waiting.add(channel);
          if (moving) return;
          moving = true;
          try { for (const c of waiting) { waiting.delete(c); await move(c); } } finally { moving = false; waiting.clear(); }
        },
      },
    };
  },
});
export default servos8;
