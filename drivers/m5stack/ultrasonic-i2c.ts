import { defineUnitDriver, receive, sleep, write } from "@pocketjs/targets/drivers/unit";

/** Distance by the echo of a sound nobody hears (RCWL-9620): 20 mm to 4.5 m. */
export const ultrasonic = defineUnitDriver({
  id: "m5stack.ultrasonic", title: "Unit Ultrasonic-I2C", signal: "i2c", addresses: [0x57],
  state: { /** millimetres */ distance: "f32", inRange: "bool" },
  start(port, ctx) {
    const chip = port.i2c();
    return {
      every: 30,
      async poll() {
        await chip.run(write(0x01)); // shout
        await sleep(120);
        const b = await chip.run(receive(3)); // micrometres
        const mm = ((b[0]! << 16) | (b[1]! << 8) | b[2]!) / 1000;
        ctx.set("inRange", mm > 0 && mm < 4500);
        ctx.set("distance", Math.min(4500, mm));
      },
    };
  },
});
export default ultrasonic;
