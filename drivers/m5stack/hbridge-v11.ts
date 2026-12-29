import { defineUnitDriver, receive, write } from "@pocketjs/targets/drivers/unit";

/** Drives one DC motor both ways. The motor's power comes in at the green terminal. */
export const hbridge = defineUnitDriver({
  id: "m5stack.hbridge", title: "Unit HBridge v1.1", signal: "i2c", addresses: [0x20],
  state: { /** -1 to 1 */ speed: "f32", /** ampere */ current: "f32" },
  methods: { drive: ["speed:f32"] },
  start(port, ctx) {
    const chip = port.i2c();
    let wanted = 0;
    const apply = () => chip.run(write(0x01, Math.round(Math.abs(wanted) * 255)), write(0x00, wanted > 0 ? 1 : wanted < 0 ? 2 : 0));
    return {
      every: 200,
      async begin() { await apply(); },
      async poll() {
        const b = await chip.run(write(0x30), receive(4));
        ctx.set("current", new DataView(b.buffer, b.byteOffset).getFloat32(0, true));
      },
      methods: { async drive(speed) { wanted = Math.min(1, Math.max(-1, speed)); ctx.set("speed", wanted); await apply(); } },
    };
  },
});
export default hbridge;
