// Standard driver interfaces. Boards provide them natively (`provideDriver`)
// or applications provide them in JS (`provideJsDriver`); application code
// imports them and does not depend on the board.
//
// Units are part of the contract: a provider converts its hardware readings
// to them. Add a member by raising nothing; change or remove one by raising
// `version`.
import { defineDriverInterface } from "../core/driver.ts";

/** Battery gauge. */
export const battery = defineDriverInterface({
  id: "battery",
  version: 1,
  description: "Battery charge and external power",
  state: {
    /** Charge, 0..100 percent. */
    level: "i32",
    /** Battery terminal voltage in millivolts; 0 when unmeasured. */
    voltageMv: "i32",
    /** The battery is charging. */
    charging: "bool",
    /** External power (USB or dock) is present. */
    external: "bool",
  },
  events: {
    /** The level fell below the provider's low threshold. */
    low: "i32",
  },
});

/** Display backlight or panel brightness. */
export const backlight = defineDriverInterface({
  id: "backlight",
  version: 1,
  description: "Display brightness",
  state: {
    /** Current brightness, 0..100 percent. */
    level: "i32",
  },
  methods: {
    /** Set brightness 0..100; `persist` stores it across reboots when the provider can. */
    setLevel: ["level:i32", "persist:bool"],
  },
});

/** Single-voice tone generator (speaker or buzzer). */
export const tone = defineDriverInterface({
  id: "tone",
  version: 1,
  description: "Beeps and tones",
  state: {
    /** Output volume, 0..100 percent. */
    volume: "i32",
  },
  methods: {
    /** Play `hz` for `ms` milliseconds; replaces a tone that is playing. */
    play: ["hz:i32", "ms:i32"],
    stop: [],
    setVolume: ["volume:i32"],
  },
});

/** Vibration motor. */
export const haptics = defineDriverInterface({
  id: "haptics",
  version: 1,
  description: "Vibration",
  methods: {
    /** Vibrate for `ms` milliseconds at `strength` 0..100. */
    pulse: ["ms:i32", "strength:i32"],
  },
});

/** One physical key. Board keys that also drive UI focus stay in `input.buttons`. */
export const button = defineDriverInterface({
  id: "button",
  version: 1,
  description: "A physical key",
  state: {
    pressed: "bool",
  },
  events: {
    /** Released after a press shorter than the long-press time. */
    click: "void",
    /** Held for the provider's long-press time. */
    longPress: "void",
  },
});

/** System power control. */
export const power = defineDriverInterface({
  id: "power",
  version: 1,
  description: "Power off, sleep and reboot",
  state: {
    /** Milliseconds since boot. */
    uptimeMs: "f64",
  },
  events: {
    /** The power key requested shutdown; the app may save state first. */
    shutdownRequested: "void",
  },
  methods: {
    powerOff: [],
    reboot: [],
    /** Light sleep for `ms` milliseconds (0: until a wake source). */
    sleep: ["ms:i32"],
  },
});

/** Accelerometer and gyroscope. */
export const imu = defineDriverInterface({
  id: "imu",
  version: 1,
  description: "Motion sensor",
  state: {
    /** Acceleration [x, y, z] in g, in the display's axis convention. */
    accel: "f32[]",
    /** Angular rate [x, y, z] in degrees per second. */
    gyro: "f32[]",
  },
  methods: {
    /** Sample rate in Hz; 0 stops sampling. */
    setRate: ["hz:i32"],
  },
});

/** The interfaces in this file, by id. */
export const standardDrivers = { battery, backlight, tone, haptics, button, power, imu } as const;
