// Network modules for ESP-IDF boards: native providers of the standard `wifi`
// and `peer` driver interfaces (drivers/std.ts). No @pocketjs/framework
// import: host configs and board files may import it.
import { defineNativeModule, provideDriver, type PocketNativeModule } from "../../core/index.ts";
import { std } from "../../drivers/index.ts";

/** A Kconfig string assignment. */
function kconfigString(name: string, value: string): string {
  if (/[\r\n\0]/.test(value)) throw new Error(`${name} must be one line`);
  return `${name}="${value.replace(/\\/g, "\\\\").replace(/"/g, '\\"')}"`;
}

// On boards with PSRAM: Wi-Fi / lwIP buffers and mbedTLS (wss:) there,
// internal RAM stays for DMA and the display.
const PSRAM_BUFFERS = ["CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y", "CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y"];

export interface EspIdfWifiOptions {
  /** The network joined until the application stores another with `wifi.connect(true, …)`. */
  readonly ssid?: string;
  /** Written to the firmware image and to `dist/`. */
  readonly password?: string;
}

/**
 * Wi-Fi station of an ESP32-S3: the `wifi` driver interface. At boot it joins
 * the network that the application stored, or the one named here, and joins
 * again whenever the link is lost.
 */
export function espIdfWifi(options: EspIdfWifiOptions = {}): PocketNativeModule {
  const { ssid = "", password = "" } = options;
  if (Buffer.byteLength(ssid) > 32) throw new Error("espIdfWifi: an SSID has at most 32 bytes");
  if (Buffer.byteLength(password) > 64) throw new Error("espIdfWifi: a password has at most 64 bytes");
  if (password && !ssid) throw new Error("espIdfWifi: a password needs an ssid");
  return defineNativeModule({
    id: "pocket-wifi",
    root: import.meta.dir,
    description: "Wi-Fi station (wifi driver interface)",
    drivers: [provideDriver(std.wifi)],
    espIdf: {
      components: ["components/pocket_wifi"],
      requires: ["pocket_wifi"],
      sdkconfig: [
        ...PSRAM_BUFFERS,
        // The default event loop's task owns the station and logs from its handlers.
        "CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE=4096",
        ...(ssid ? [kconfigString("CONFIG_POCKET_WIFI_SSID", ssid), kconfigString("CONFIG_POCKET_WIFI_PASSWORD", password)] : []),
      ],
    },
    hooks: { headers: ["pocket_wifi.h"], init: "pocket_wifi_init" },
  });
}

export interface EspIdfPeerOptions {
  /** The peer: a `ws:` or `wss:` URL. */
  readonly url: string;
}

/**
 * A message link to one peer over WebSocket: the `peer` driver interface. The
 * link opens when a network interface has an address (`espIdfWifi`, or one the
 * program brings up) and opens again after it was lost.
 *
 * ```ts
 * host: sugaratRound.compose({
 *   modules: [
 *     espIdfWifi({ ssid: process.env.POCKET_WIFI_SSID, password: process.env.POCKET_WIFI_PASSWORD }),
 *     espIdfPeer({ url: "ws://192.168.1.20:8787/pad" }),
 *   ],
 * })
 * ```
 *
 * It raises `CONFIG_POCKET_BRIDGE_TEXT_MAX` to 4096, the longest inbox
 * publication; a received message can be up to 4080 bytes.
 */
export function espIdfPeer(options: EspIdfPeerOptions): PocketNativeModule {
  let url: URL;
  try {
    url = new URL(options.url);
  } catch {
    throw new Error(`espIdfPeer: not a URL: ${options.url}`);
  }
  if (url.protocol !== "ws:" && url.protocol !== "wss:") throw new Error("espIdfPeer: the URL must be ws: or wss:");
  if (url.username || url.password || url.hash) throw new Error("espIdfPeer: the URL has no user, password or fragment");
  return defineNativeModule({
    id: "pocket-peer",
    root: import.meta.dir,
    description: "Message link to one peer over WebSocket (peer driver interface)",
    drivers: [provideDriver(std.peer)],
    espIdf: {
      components: ["components/pocket_peer"],
      requires: ["pocket_peer"],
      sdkconfig: [...PSRAM_BUFFERS, "CONFIG_POCKET_BRIDGE_TEXT_MAX=4096", kconfigString("CONFIG_POCKET_PEER_URL", url.href)],
    },
    hooks: { headers: ["pocket_peer.h"], init: "pocket_peer_init", beforeFrame: "pocket_peer_before_frame" },
  });
}
