import { defineUnitDriver, receive, sleep, write } from "@pocketjs/targets/drivers/unit";

function crc8(a: number, b: number): number {
  let crc = 0xff;
  for (const byte of [a, b]) {
    crc ^= byte;
    for (let i = 0; i < 8; i++) crc = crc & 0x80 ? ((crc << 1) ^ 0x31) & 255 : crc << 1;
  }
  return crc;
}

/** CO2 in the air, by the light it swallows (SCD41). A new reading comes every five seconds. */
export const co2l = defineUnitDriver({
  id: "m5stack.co2l", title: "Unit CO2L", signal: "i2c", addresses: [0x62],
  state: { /** ppm */ co2: "u32", /** °C */ temperature: "f32", /** % */ humidity: "f32" },
  events: { measured: "i32" },
  start(port, ctx) {
    const chip = port.i2c();
    /** Sends a command and collects the answer a millisecond later: words of two bytes, each with a checksum. */
    async function ask(hi: number, lo: number, words: number): Promise<number[]> {
      await chip.run(write(hi, lo));
      const b = await chip.run(receive(words * 3)), out: number[] = [];
      for (let i = 0; i < b.length; i += 3) {
        if (crc8(b[i]!, b[i + 1]!) !== b[i + 2]) throw new Error("the checksum of the reading is wrong");
        out.push((b[i]! << 8) | b[i + 1]!);
      }
      return out;
    }
    return {
      every: 1000,
      async begin() {
        await chip.run(write(0x3f, 0x86)); // stop: it may still run from before, and then takes no other command
        await sleep(500);
        await chip.run(write(0x21, 0xb1)); // measure every five seconds
      },
      async poll() {
        const [ready] = await ask(0xe4, 0xb8, 1);
        if (!(ready! & 0x7ff)) return;
        const [co2, t, h] = await ask(0xec, 0x05, 3);
        ctx.set("co2", co2!);
        ctx.set("temperature", -45 + (175 * t!) / 65535);
        ctx.set("humidity", (100 * h!) / 65535);
        ctx.emit("measured", co2!);
      },
    };
  },
});
export default co2l;
