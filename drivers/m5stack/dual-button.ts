import { defineUnitDriver, WHITE, YELLOW } from "@pocketjs/targets/drivers/unit";

/** A red button on the yellow wire and a blue one on the white wire. Each connects its wire to ground while it is held. */
export const dualButton = defineUnitDriver({
  id: "m5stack.dualButton", title: "Unit Dual Button", signal: "gpio",
  state: { red: "bool", blue: "bool" },
  events: { redPress: "void", bluePress: "void" },
  start(port, ctx) {
    const redWire = port.wire(YELLOW), blueWire = port.wire(WHITE);
    let red = false, blue = false;
    return {
      every: 20,
      async begin() { await redWire.input("up"); await blueWire.input("up"); },
      async poll() {
        const [r, b] = await Promise.all([redWire.level(), blueWire.level()]);
        if (!r !== red) { red = !r; ctx.set("red", red); if (red) ctx.emit("redPress"); }
        if (!b !== blue) { blue = !b; ctx.set("blue", blue); if (blue) ctx.emit("bluePress"); }
      },
    };
  },
});
export default dualButton;
