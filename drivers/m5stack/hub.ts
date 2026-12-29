import { defineUnitDriver } from "@pocketjs/targets/drivers/unit";

/** Three sockets on the same two wires. There is no chip in it, so two units with one address cannot share it, and `online` only says that the driver runs. */
export const hub = defineUnitDriver({
  id: "m5stack.hub", title: "Unit Hub", signal: "gpio",
  state: {},
  start: (port) => ({ channel: (n) => ({ name: `${port.bus.name}/${n}`, transact: port.bus.transact }) }),
});
export default hub;
