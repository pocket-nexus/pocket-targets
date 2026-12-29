import { defineUnitDriver, WHITE } from "@pocketjs/targets/drivers/unit";

const FULL = 2500; // millivolts at the end of the turn

/** A knob: the voltage on the white wire says how far it is turned. */
export const angle = defineUnitDriver({
  id: "m5stack.angle", title: "Unit Angle", signal: "adc",
  state: { /** 0 to 1 */ position: "f32", millivolts: "u32" },
  start(port, ctx) {
    const wiper = port.wire(WHITE);
    return {
      every: 40,
      async poll() {
        const mv = await wiper.millivolts();
        ctx.set("millivolts", mv);
        ctx.set("position", Math.min(1, mv / FULL));
      },
    };
  },
});
export default angle;
