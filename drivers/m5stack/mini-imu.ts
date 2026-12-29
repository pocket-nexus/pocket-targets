import { defineUnitDriver, sleep, write } from "@pocketjs/targets/drivers/unit";

const G = 4096; // counts per g when the range is 8 g
const DEGREE = 16.4; // counts per degree a second when the range is 2000
const deg = 180 / Math.PI;

/** Feels which way is down and how fast it turns (MPU6886). */
export const miniImu = defineUnitDriver({
  id: "m5stack.miniImu", title: "Unit Mini IMU", signal: "i2c", addresses: [0x68],
  state: {
    /** g */ ax: "f32", ay: "f32", az: "f32",
    /** degrees a second */ gx: "f32", gy: "f32", gz: "f32",
    /** degrees: the right side down */ roll: "f32", /** degrees: the front down */ pitch: "f32",
    /** °C, of the chip */ temperature: "f32",
  },
  start(port, ctx) {
    const chip = port.i2c();
    return {
      every: 20,
      async begin() {
        if ((await chip.read(0x75))[0] !== 0x19) throw new Error("the chip at 0x68 is no MPU6886");
        await chip.write(0x6b, 0x80); // back to how it left the factory: asleep
        await sleep(10);
        await chip.write(0x6b, 0x01); // awake
        await sleep(10);
        await chip.run(write(0x1c, 0x10), write(0x1b, 0x18)); // ranges: 8 g, 2000 degrees a second
      },
      async poll() {
        const b = await chip.read(0x3b, 14);
        const at = (i: number) => ((b[2 * i]! << 24) | (b[2 * i + 1]! << 16)) >> 16;
        const ax = at(0) / G, ay = at(1) / G, az = at(2) / G;
        ctx.set("ax", ax); ctx.set("ay", ay); ctx.set("az", az);
        ctx.set("temperature", at(3) / 326.8 + 25);
        ctx.set("gx", at(4) / DEGREE); ctx.set("gy", at(5) / DEGREE); ctx.set("gz", at(6) / DEGREE);
        ctx.set("roll", Math.atan2(-ax, az) * deg);
        ctx.set("pitch", Math.atan2(ay, Math.hypot(ax, az)) * deg);
      },
    };
  },
});
export default miniImu;
