import { BusError, BusOp, BusStatus, defineUnitDriver, write, type BusPort } from "@pocketjs/targets/drivers/unit";

/** Six sockets behind an I2C switch (PCA9548A): units with the same address can live side by side. Dial it to 0x71 or up when an ENV-III hangs on it. */
export const pahub = defineUnitDriver({
  id: "m5stack.pahub", title: "Unit PaHub v2.1", signal: "i2c", addresses: [0x70],
  state: {},
  start(port) {
    const chip = port.i2c();
    const sockets = new Map<number, BusPort>();
    function socket(n: number): BusPort {
      const name = `${port.bus.name}/${n}`;
      return {
        name,
        transact(op, payload) {
          if (op !== BusOp.i2c && op !== BusOp.probe) return Promise.reject(new BusError(BusStatus.unsupported, `${name} carries I2C only`));
          // One byte says which sockets are open. A port carries out its transactions in order, so the two
          // that are handed over here in one go stay together: no other unit can switch in between.
          const open = chip.run(write(1 << n)), done = port.bus.transact(op, payload);
          return Promise.all([open, done]).then(([, data]) => data);
        },
      };
    }
    return {
      begin: async () => { await chip.run(write(0)); }, // all closed
      channel(n) {
        if (!Number.isInteger(n) || n < 0 || n > 5) throw new RangeError(`the sockets are 0 to 5, not ${n}`);
        if (!sockets.has(n)) sockets.set(n, socket(n));
        return sockets.get(n)!;
      },
    };
  },
});
export default pahub;
