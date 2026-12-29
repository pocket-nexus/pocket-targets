import { defineUnitDriver, WHITE, YELLOW } from "@pocketjs/targets/drivers/unit";

const DARK = 3300; // millivolts with no light at all

/** A light sensor. The voltage on the white wire falls as it gets brighter; the yellow wire goes low past the threshold set with its screw. */
export const light = defineUnitDriver({
  id: "m5stack.light", title: "Unit Light", signal: "adc",
  state: { /** 0 is dark, 1 is as bright as it can tell */ brightness: "f32", /** brighter than the screw is set to */ bright: "bool" },
  start(port, ctx) {
    const cell = port.wire(WHITE), threshold = port.wire(YELLOW);
    return {
      begin: () => threshold.input("up"),
      async poll() {
        const [mv, high] = await Promise.all([cell.millivolts(), threshold.level()]);
        ctx.set("brightness", Math.max(0, 1 - mv / DARK));
        ctx.set("bright", !high);
      },
    };
  },
});
export default light;
