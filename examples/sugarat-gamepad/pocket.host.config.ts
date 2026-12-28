import { defineHostConfig } from "@pocketjs/framework/host-config";
import { espIdfPeer, espIdfWifi } from "../../kits/esp-idf/net.ts";
import { sugaratRound } from "../../targets/sugarat-esp32s3-round/index.ts";

// Set at build time: the badge's network, and the pad URL that
// `bun relay/server.ts` prints. They end up in dist/ and in the image.
const { POCKET_WIFI_SSID, POCKET_WIFI_PASSWORD, POCKET_RELAY_URL = "ws://192.168.1.10:8787/pad" } = process.env;

export default defineHostConfig({
  host: sugaratRound.compose({
    modules: [
      espIdfWifi({ ssid: POCKET_WIFI_SSID, password: POCKET_WIFI_PASSWORD }),
      espIdfPeer({ url: POCKET_RELAY_URL }),
    ],
  }),
  app: {
    id: "dev.pocketjs.sugarat.gamepad",
    title: "Sugarat Gamepad",
    version: "0.1.0",
    entry: "main.tsx",
    output: "sugarat-gamepad",
    framework: "solid",
    viewport: { fixed: { logical: [360, 360], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked", "driver.wifi", "driver.peer", "driver.tone", "driver.button"],
    tickHz: 60,
  },
});
