import { defineUnitDriver, YELLOW } from "@pocketjs/targets/drivers/unit";

/** One relay for up to 3 A. A high level on the yellow wire pulls it in. */
export const relay = defineUnitDriver({
  id: "m5stack.relay", title: "Unit Relay", signal: "gpio",
  state: { closed: "bool" },
  methods: { set: ["closed:bool"] },
  start(port, ctx) {
    const coil = port.wire(YELLOW);
    let wanted = false;
    return {
      begin: () => coil.set(wanted),
      methods: { set(closed) { wanted = closed; ctx.set("closed", closed); return coil.set(closed); } },
    };
  },
});
export default relay;
