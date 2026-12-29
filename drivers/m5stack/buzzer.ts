import { defineUnitDriver, sleep, YELLOW } from "@pocketjs/targets/drivers/unit";

/** A buzzer without a tone of its own: it follows the square wave on the yellow wire, loudest near 4 kHz. */
export const buzzer = defineUnitDriver({
  id: "m5stack.buzzer", title: "Unit Buzzer", signal: "pwm",
  state: { /** 0 when silent */ hz: "u32" },
  methods: { /** ms 0 plays until `silence()` or the next tone */ tone: ["hz:u32", "ms:u32"], silence: [] },
  start(port, ctx) {
    const wire = port.wire(YELLOW);
    let turn = 0; // a later tone takes over from an earlier one
    const play = (hz: number) => { ctx.set("hz", hz); return wire.pwm(hz, hz ? 0.5 : 0); };
    return {
      begin: () => play(0),
      methods: {
        async tone(hz, ms) {
          const mine = ++turn;
          await play(Math.min(8000, Math.max(50, hz)));
          if (!ms) return;
          await sleep(ms);
          if (mine === turn) await play(0);
        },
        silence() { turn++; return play(0); },
      },
    };
  },
});
export default buzzer;
