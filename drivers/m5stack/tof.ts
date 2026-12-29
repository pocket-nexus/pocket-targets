import { defineUnitDriver, read, sleep, write } from "@pocketjs/targets/drivers/unit";

type Pairs = readonly (readonly [register: number, value: number])[];
/** ST gives these numbers without saying what they mean. Register 0xff turns the page. */
const TUNING: Pairs = [
  [0xff, 1], [0x00, 0], [0xff, 0], [0x09, 0], [0x10, 0], [0x11, 0], [0x24, 0x01], [0x25, 0xff], [0x75, 0], [0xff, 1], [0x4e, 0x2c], [0x48, 0], [0x30, 0x20], [0xff, 0],
  [0x30, 0x09], [0x54, 0], [0x31, 0x04], [0x32, 0x03], [0x40, 0x83], [0x46, 0x25], [0x60, 0], [0x27, 0], [0x50, 0x06], [0x51, 0], [0x52, 0x96], [0x56, 0x08], [0x57, 0x30],
  [0x61, 0], [0x62, 0], [0x64, 0], [0x65, 0], [0x66, 0xa0], [0xff, 1], [0x22, 0x32], [0x47, 0x14], [0x49, 0xff], [0x4a, 0], [0xff, 0], [0x7a, 0x0a], [0x7b, 0], [0x78, 0x21],
  [0xff, 1], [0x23, 0x34], [0x42, 0], [0x44, 0xff], [0x45, 0x26], [0x46, 0x05], [0x40, 0x40], [0x0e, 0x06], [0x20, 0x1a], [0x43, 0x40], [0xff, 0], [0x34, 0x03], [0x35, 0x44],
  [0xff, 1], [0x31, 0x04], [0x4b, 0x09], [0x4c, 0x05], [0x4d, 0x04], [0xff, 0], [0x44, 0], [0x45, 0x20], [0x47, 0x08], [0x48, 0x28], [0x67, 0], [0x70, 0x04], [0x71, 0x01],
  [0x72, 0xfe], [0x76, 0], [0x77, 0], [0xff, 1], [0x0d, 0x01], [0xff, 0], [0x80, 1], [0x01, 0xf8], [0xff, 1], [0x8e, 0x01], [0x00, 1], [0xff, 0], [0x80, 0],
];

/** Distance by the time light takes to come back (VL53L0X): 30 mm to 2 m. */
export const tof = defineUnitDriver({
  id: "m5stack.tof", title: "Unit ToF", signal: "i2c", addresses: [0x29],
  state: { /** millimetres; 2000 when nothing comes back */ distance: "u32", inRange: "bool" },
  start(port, ctx) {
    const chip = port.i2c();
    const put = (...pairs: Pairs) => chip.run(...pairs.map(([register, value]) => write(register, value)));
    const get = async (register: number) => (await chip.read(register))[0]!;
    async function until(register: number, ready: (value: number) => boolean) {
      for (let i = 0; i < 100; i++) { if (ready(await get(register))) return; await sleep(2); }
      throw new Error("the sensor does not get ready");
    }
    async function calibrate(step: number, start: number) {
      await put([0x01, step], [0x00, start]);
      await until(0x13, (state) => (state & 7) !== 0);
      await put([0x0b, 1], [0x00, 0]);
    }
    return {
      every: 50,
      async begin() {
        if ((await get(0xc0)) !== 0xee) throw new Error("the chip at 0x29 is no VL53L0X");
        await put([0x89, (await get(0x89)) | 1], [0x88, 0], [0x80, 1], [0xff, 1], [0x00, 0]);
        const stop = await get(0x91);
        await put([0x00, 1], [0xff, 0], [0x80, 0]);
        await put([0x60, (await get(0x60)) | 0x12]);
        await chip.run(write(0x44, 0x00, 0x20), write(0x01, 0xff));

        // Its reference diodes: how many the maker found good, and which.
        await put([0x80, 1], [0xff, 1], [0x00, 0], [0xff, 6]);
        await put([0x83, (await get(0x83)) | 4], [0xff, 7], [0x81, 1], [0x80, 1], [0x94, 0x6b], [0x83, 0]);
        await until(0x83, (state) => state !== 0);
        await put([0x83, 1]);
        const info = await get(0x92);
        await put([0x81, 0], [0xff, 6]);
        await put([0x83, (await get(0x83)) & ~4], [0xff, 1], [0x00, 1], [0xff, 0], [0x80, 0]);
        const good = await chip.read(0xb0, 6);
        let left = info & 0x7f;
        for (let i = 0; i < 48; i++) {
          const bit = 1 << (i & 7);
          if (i < (info & 0x80 ? 12 : 0) || !left) good[i >> 3]! &= ~bit;
          else if (good[i >> 3]! & bit) left--;
        }
        await put([0xff, 1], [0x4f, 0], [0x4e, 0x2c], [0xff, 0], [0xb6, 0xb4]);
        await chip.write(0xb0, ...good);

        await put(...TUNING, [0x0a, 0x04]); // and tell of every new reading
        await put([0x84, (await get(0x84)) & ~0x10], [0x0b, 1], [0x01, 0xe8]);
        await calibrate(0x01, 0x41);
        await calibrate(0x02, 0x01);
        // From here it measures by itself, again and again.
        await put([0x01, 0xe8], [0x80, 1], [0xff, 1], [0x00, 0], [0x91, stop], [0x00, 1], [0xff, 0], [0x80, 0], [0x00, 0x02]);
      },
      async poll() {
        const b = await chip.run(read(0x13), read(0x1e, 2));
        if (!(b[0]! & 7)) return; // nothing new yet
        await chip.write(0x0b, 1);
        const mm = (b[1]! << 8) | b[2]!; // 8190 and the like: nothing came back
        ctx.set("inRange", mm < 2000);
        ctx.set("distance", Math.min(2000, mm));
      },
    };
  },
});
export default tof;
