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

/** Wi-Fi station. */
export const wifi = defineDriverInterface({
  id: "wifi",
  version: 1,
  description: "Wi-Fi station: join a network, link state",
  state: {
    /** 0 off (no network wanted), 1 connecting, 2 connected (has an address), 3 failed (the provider tries again). */
    status: "i32",
    /** The network joined or being joined; "" when none. */
    ssid: "string",
    /** The station's IPv4 address while connected, dotted; "" otherwise. */
    ip: "string",
    /** Signal strength in dBm while connected; 0 otherwise. */
    rssi: "i32",
  },
  events: {
    /** The station got an address. */
    connected: "void",
    /** The link went down or an attempt failed; the value is the provider's reason code (ESP-IDF: `wifi_err_reason_t`). */
    disconnected: "i32",
  },
  methods: {
    /** The network the next `connect` joins, at most 32 bytes. */
    setSsid: ["ssid:string"],
    /** Join the network named by `setSsid` ("" for an open network); `persist` keeps both across reboots. */
    connect: ["persist:bool", "password:string"],
    disconnect: [],
    /** Disconnect and erase the stored network. */
    forget: [],
  },
});

/**
 * A link that carries text messages to one peer. The firmware's configuration
 * names the peer and the provider keeps the link open, so the application
 * needs no address and opens no connection. Messages that arrive are
 * delivered through `inbox` with acknowledgement, so that none is lost
 * between frames: read them with `usePeer` from
 * `@pocketjs/targets/drivers/peer`, not from the raw state.
 */
export const peer = defineDriverInterface({
  id: "peer",
  version: 1,
  description: "Text messages to and from one peer that the firmware names",
  state: {
    /** 0 the device has no network yet, 1 connecting, 2 open. */
    status: "i32",
    /**
     * The unacknowledged messages, oldest first: `<seq>|` and then `<length>:<text>` per message,
     * `seq` the number of the first one and `length` in UTF-16 code units. See `drivers/inbox.ts`.
     */
    inbox: "string",
    /** Messages received and sent since boot. */
    received: "u32",
    sent: "u32",
    /** Messages dropped since boot: the link was not open, the inbox or the send queue was full, or one was too long. */
    dropped: "u32",
  },
  events: {
    opened: "void",
    /** The open link was lost; the value is a WebSocket close code (1006 without a closing handshake). */
    closed: "i32",
  },
  methods: {
    /** Send a text message; dropped while the link is not open. */
    send: ["data:string"],
    /** The application has handled the inbox up to message `seq`. */
    ack: ["seq:u32"],
  },
});

/** The interfaces in this file, by id. */
export const standardDrivers = { battery, backlight, tone, haptics, button, power, imu, wifi, peer } as const;
