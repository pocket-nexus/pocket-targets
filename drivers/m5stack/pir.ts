import { defineUnitDriver, WHITE } from "@pocketjs/targets/drivers/unit";

/** Sees warm bodies that move. The white wire goes high, and stays high for about two seconds after the last movement. */
export const pir = defineUnitDriver({
  id: "m5stack.pir", title: "Unit PIR", signal: "gpio",
  state: { motion: "bool" },
  events: { detected: "void" },
  start(port, ctx) {
    const out = port.wire(WHITE);
    let motion = false;
    return {
      every: 50,
      begin: () => out.input("down"),
      async poll() {
        const now = await out.level();
        if (now === motion) return;
        motion = now;
        ctx.set("motion", now);
        if (now) ctx.emit("detected");
      },
    };
  },
});
export default pir;
