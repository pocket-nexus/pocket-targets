import { defineUnitDriver, read, receive, sleep, write } from "@pocketjs/targets/drivers/unit";

/** Sensirion's checksum over two bytes. */
function crc8(a: number, b: number): number {
  let crc = 0xff;
  for (const byte of [a, b]) {
    crc ^= byte;
    for (let i = 0; i < 8; i++) crc = crc & 0x80 ? ((crc << 1) ^ 0x31) & 255 : crc << 1;
  }
  return crc;
}
const signed = (hi: number, lo: number) => ((hi << 24) | (lo << 16)) >> 16;

/** Two chips: an SHT30 (0x44) for temperature and humidity, a QMP6988 (0x70) for air pressure. A PaHub also lives at 0x70: set the hub to another address when this unit hangs on it. */
export const envIii = defineUnitDriver({
  id: "m5stack.envIii", title: "Unit ENV-III", signal: "i2c", addresses: [0x44, 0x70],
  state: { /** °C */ temperature: "f32", /** % */ humidity: "f32", /** hPa */ pressure: "f32" },
  start(port, ctx) {
    const sht = port.i2c(), qmp = port.i2c(0x70);
    let k: number[] = [];

    async function warmth() {
      await sht.run(write(0x24, 0x00)); // measure once, high repeatability
      await sleep(16);
      const b = await sht.run(receive(6));
      if (crc8(b[0]!, b[1]!) !== b[2] || crc8(b[3]!, b[4]!) !== b[5]) throw new Error("the checksum of the reading is wrong");
      ctx.set("temperature", -45 + (175 * ((b[0]! << 8) | b[1]!)) / 65535);
      ctx.set("humidity", (100 * ((b[3]! << 8) | b[4]!)) / 65535);
    }
    async function pressure() {
      const b = await qmp.run(read(0xf7, 6));
      const raw = (i: number) => ((b[i]! << 16) | (b[i + 1]! << 8) | b[i + 2]!) - 0x800000;
      const p = raw(0), d = raw(3);
      const [b00, bt1, bt2, bp1, b11, bp2, b12, b21, bp3, a0, a1, a2] = k as [number, number, number, number, number, number, number, number, number, number, number, number];
      const t = a0 + a1 * d + a2 * d * d; // 1/256 °C
      const pa = b00 + bt1 * t + bp1 * p + b11 * t * p + bt2 * t * t + bp2 * p * p + b12 * p * t * t + b21 * p * p * t + bp3 * p * p * p;
      ctx.set("pressure", pa / 100);
    }
    return {
      every: 500,
      async begin() {
        await warmth();
        if ((await qmp.read(0xd1))[0] !== 0x5c) throw new Error("the chip at 0x70 is no QMP6988");
        // Every chip carries its own calibration: twelve numbers, of which two have twenty bits.
        const c = await qmp.read(0xa0, 25);
        const at = (i: number) => signed(c[2 * i]!, c[2 * i + 1]!);
        const part = (i: number, base: number, span: number) => base + (span * at(i)) / 32767;
        k = [
          at(0) + (c[24]! >> 4) / 16, part(1, 0.1, 0.091), part(2, 1.2e-8, 1.2e-6), part(3, 0.033, 0.019), part(4, 2.1e-7, 1.4e-7), part(5, -6.3e-10, 3.5e-10),
          part(6, 2.9e-13, 7.6e-13), part(7, 2.1e-15, 1.2e-14), part(8, 1.3e-16, 7.9e-17), at(9) + (c[24]! & 15) / 16, part(10, -0.0063, 0.00043), part(11, -1.9e-11, 1.2e-10),
        ];
        await qmp.run(write(0xf5, 0x00), write(0xf1, 0x02), write(0xf4, 0x33)); // smooth over 4, measure all the time
        await sleep(60);
      },
      async poll() { await warmth(); await pressure(); },
    };
  },
});
export default envIii;
