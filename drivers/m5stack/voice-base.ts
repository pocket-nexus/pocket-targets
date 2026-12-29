import { BusError, BusOp, BusStatus, defineUnitDriver, sleep, write } from "@pocketjs/targets/drivers/unit";

/** Loudspeaker and microphone under an Atom: a codec (ES8311) and an amplifier behind a port expander (PI4IOE5V6408).
 *  Volume and mute are the real registers. Sound itself travels over I2S, which the boards do not do yet: `tone` sounds
 *  in the simulator, and on a board `speaks` stays false. */
export const voiceBase = defineUnitDriver({
  id: "m5stack.voiceBase", title: "Atomic Voice Base", signal: "i2c", addresses: [0x18, 0x43],
  state: { /** % */ volume: "u32", muted: "bool", hz: "u32", /** a tone came through */ speaks: "bool" },
  methods: { tone: ["hz:u32", "ms:u32"], silence: [], setVolume: ["percent:u32"], mute: ["muted:bool"] },
  start(port, ctx) {
    const codec = port.i2c(), pins = port.i2c(0x43);
    let volume = 60, muted = false, turn = 0;
    ctx.set("volume", volume);
    const loudness = () => codec.write(0x32, volume ? Math.floor((volume * 256) / 100) - 1 : 0);
    const amplifier = () => pins.write(0x05, muted ? 0x00 : 0xff);
    async function play(hz: number) {
      try {
        await port.bus.transact(BusOp.tone, Uint8Array.of(hz & 255, (hz >> 8) & 255, (hz >> 16) & 255, 0));
        ctx.set("hz", hz); ctx.set("speaks", true);
      } catch (e) {
        if (!(e instanceof BusError && e.status === BusStatus.unsupported)) throw e;
        ctx.set("speaks", false);
      }
    }
    return {
      async begin() {
        const [a, b] = await codec.read(0xfd, 2);
        if (a !== 0x83 || b !== 0x11) throw new Error("the chip at 0x18 is no ES8311");
        await pins.run(write(0x07, 0x00), write(0x0d, 0xff), write(0x03, 0x6f)); // which of its pins are outputs
        await codec.write(0x00, 0x1f); // reset
        await sleep(20);
        await codec.run(write(0x00, 0x00), write(0x00, 0x80), write(0x0d, 0x01), write(0x0e, 0x02), write(0x12, 0x00), write(0x13, 0x10), write(0x1c, 0x6a), write(0x37, 0x08), write(0x31, 0x00));
        await loudness();
        await amplifier();
      },
      methods: {
        async tone(hz, ms) {
          const mine = ++turn;
          await play(Math.min(20000, hz));
          if (!ms) return;
          await sleep(ms);
          if (mine === turn) await play(0);
        },
        silence() { turn++; return play(0); },
        setVolume(percent) { volume = Math.min(100, percent); ctx.set("volume", volume); return loudness(); },
        mute(value) { muted = value; ctx.set("muted", value); return amplifier(); },
      },
    };
  },
});
export default voiceBase;
