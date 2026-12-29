import { defineUnitDriver, receive, write } from "@pocketjs/targets/drivers/unit";

/** Registers 0x2d to 0x87 as ST's ultra light driver sets them. */
const SETUP = [
  0, 0, 0, 1, 2, 0, 2, 8, 0, 8, 16, 1, 1, 0, 0, 0, 0, 255, 0, 15, 0, 0, 0, 0, 0, 32, 11, 0, 0, 2, 10, 33, 0, 0, 5, 0, 0, 0, 0, 200, 0, 0, 56, 255, 1, 0, 8, 0, 0, 1, 204, 15, 1, 241, 13, 1, 104, 0,
  128, 8, 184, 0, 0, 0, 0, 15, 137, 0, 0, 0, 0, 0, 0, 0, 1, 15, 13, 14, 14, 0, 0, 2, 199, 255, 155, 0, 0, 0, 1, 0, 0,
];

/** Distance by the time light takes to come back (VL53L1X): 40 mm to 4 m. Its registers have numbers of two bytes. */
export const tof4m = defineUnitDriver({
  id: "m5stack.tof4m", title: "Unit ToF4M", signal: "i2c", addresses: [0x29],
  state: { /** millimetres; 4000 when nothing comes back */ distance: "u32", inRange: "bool" },
  start(port, ctx) {
    const chip = port.i2c();
    return {
      every: 50,
      async begin() {
        const [hi, lo] = await chip.run(write(0x01, 0x0f), receive(2));
        if (hi !== 0xea || lo !== 0xcc) throw new Error("the chip at 0x29 is no VL53L1X");
        await chip.write(0x00, 0x2d, ...SETUP);
        await chip.run(
          write(0x00, 0x5e, 0x00, 0xad), write(0x00, 0x61, 0x00, 0xc6), // far range, 50 ms for each reading
          write(0x00, 0x08, 0x09), write(0x00, 0x0b, 0x00),
          write(0x00, 0x86, 0x01), write(0x00, 0x87, 0x40), // clear, start
        );
      },
      async poll() {
        const b = await chip.run(write(0x00, 0x30), receive(2), write(0x00, 0x89), receive(1), write(0x00, 0x96), receive(2));
        const ready = b[0]! & 0x10 ? 0 : 1; // which level of its signal means "new"
        if ((b[1]! & 1) !== ready) return;
        await chip.write(0x00, 0x86, 0x01);
        const good = (b[2]! & 0x1f) === 9;
        ctx.set("inRange", good);
        ctx.set("distance", good ? (b[3]! << 8) | b[4]! : 4000);
      },
    };
  },
});
export default tof4m;
