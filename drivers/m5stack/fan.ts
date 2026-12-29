import { defineUnitDriver, YELLOW } from "@pocketjs/targets/drivers/unit";

/** A small fan. The share of time the yellow wire is high sets its speed. */
export const fan = defineUnitDriver({
  id: "m5stack.fan", title: "Unit Fan", signal: "pwm",
  state: { /** 0 to 1 */ speed: "f32" },
  methods: { set: ["speed:f32"] },
  start(port, ctx) {
    const wire = port.wire(YELLOW);
    let wanted = 0;
    const drive = () => wire.pwm(wanted ? 250 : 0, wanted);
    return {
      begin: drive,
      methods: { set(speed) { wanted = Math.min(1, Math.max(0, speed)); ctx.set("speed", wanted); return drive(); } },
    };
  },
});
export default fan;
