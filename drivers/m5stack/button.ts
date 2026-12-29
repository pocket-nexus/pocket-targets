import { defineUnitDriver, WHITE } from "@pocketjs/targets/drivers/unit";

/** One button. It connects the white wire to ground while it is held. */
export const button = defineUnitDriver({
  id: "m5stack.button", title: "Unit Button", signal: "gpio",
  state: { pressed: "bool" },
  events: { press: "void", release: "void" },
  start(port, ctx) {
    const key = port.wire(WHITE);
    let down = false;
    return {
      every: 20,
      begin: () => key.input("up"), // so that an empty port reads as "not pressed"
      async poll() {
        const now = !(await key.level());
        if (now === down) return;
        down = now;
        ctx.set("pressed", now);
        ctx.emit(now ? "press" : "release");
      },
    };
  },
});
export default button;
