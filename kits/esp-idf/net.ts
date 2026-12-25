// Wi-Fi station and WebSocket client for ESP-IDF boards: native providers of
// the standard `wifi` and `websocket` driver interfaces (drivers/std.ts).
// No @pocketjs/framework import: host configs and board files may import it.
import { defineNativeModule, provideDriver } from "../../core/index.ts";
import { std } from "../../drivers/index.ts";

/**
 * Optional module for any ESP-IDF target with Wi-Fi (ESP32-S3; ESP32-P4
 * boards need a Wi-Fi companion chip, which this module does not set up):
 *
 * - `wifi`: joins the network stored with `connect(persist = true)`, or
 *   `CONFIG_POCKET_NET_WIFI_SSID` / `_PASSWORD`, at boot; reconnects.
 * - `websocket`: one client connection, text messages, TCP_NODELAY.
 *
 * ```ts
 * host: sugaratRound.compose({
 *   modules: [espIdfNet],
 *   sdkconfig: [`CONFIG_POCKET_NET_WIFI_SSID="${process.env.WIFI_SSID ?? ""}"`],
 * })
 * ```
 *
 * It raises `CONFIG_POCKET_BRIDGE_TEXT_MAX` to 4096, the longest inbox
 * publication; a received message can be up to 4078 bytes.
 */
export const espIdfNet = defineNativeModule({
  id: "pocket-net",
  root: import.meta.dir,
  description: "Wi-Fi station and WebSocket client (wifi, websocket driver interfaces)",
  drivers: [provideDriver(std.wifi), provideDriver(std.websocket)],
  espIdf: {
    components: ["components/pocket_net"],
    requires: ["pocket_net"],
    sdkconfig: [
      "CONFIG_POCKET_BRIDGE_TEXT_MAX=4096",
      // On boards with PSRAM: Wi-Fi / lwIP buffers and mbedTLS (wss:) there,
      // internal RAM stays for DMA and the display.
      "CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y",
      "CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y",
    ],
  },
  hooks: {
    headers: ["pocket_net.h"],
    init: "pocket_net_init",
    beforeFrame: "pocket_net_before_frame",
  },
});
