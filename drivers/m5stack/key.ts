import { defineUnitDriver, WHITE, YELLOW } from "@pocketjs/targets/drivers/unit";

/** A keyboard key on the white wire, with a coloured light (WS2812) on the yellow one. */
export const key = defineUnitDriver({
  id: "m5stack.key", title: "Unit Key", signal: "pixels",
  state: { pressed: "bool" },
  events: { press: "void", release: "void" },
  methods: { light: ["rgb:u32"] },
  start(port, ctx) {
    const cap = port.wire(WHITE), lamp = port.wire(YELLOW);
    let down = false, colour = 0;
    return {
      every: 20,
      async begin() { await cap.input("up"); await lamp.pixels(colour); },
      async poll() {
        const now = !(await cap.level());
        if (now === down) return;
        down = now;
        ctx.set("pressed", now);
        ctx.emit(now ? "press" : "release");
      },
      methods: { light(rgb) { colour = rgb & 0xffffff; return lamp.pixels(colour); } },
    };
  },
});
export default key;
