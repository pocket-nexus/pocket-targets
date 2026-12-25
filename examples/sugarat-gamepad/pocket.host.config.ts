import { defineHostConfig } from "@pocketjs/framework/host-config";
import { espIdfNet } from "../../kits/esp-idf/net.ts";
import { sugaratRound } from "../../targets/sugarat-esp32s3-round/index.ts";

// POCKET_WIFI_SSID / POCKET_WIFI_PASSWORD at build time become the badge's
// default network (Kconfig, in dist/ only). A network stored on the badge
// with wifi.connect(persist = true) takes precedence.
const kconfigString = (value: string) => `"${value.replace(/\\/g, "\\\\").replace(/"/g, '\\"')}"`;
const wifi = process.env.POCKET_WIFI_SSID
  ? [
      `CONFIG_POCKET_NET_WIFI_SSID=${kconfigString(process.env.POCKET_WIFI_SSID)}`,
      `CONFIG_POCKET_NET_WIFI_PASSWORD=${kconfigString(process.env.POCKET_WIFI_PASSWORD ?? "")}`,
    ]
  : [];

export default defineHostConfig({
  host: sugaratRound.compose({ modules: [espIdfNet], sdkconfig: wifi }),
  app: {
    id: "dev.pocketjs.sugarat.gamepad",
    title: "Sugarat Gamepad",
    version: "0.1.0",
    entry: "main.tsx",
    output: "sugarat-gamepad",
    framework: "solid",
    viewport: { fixed: { logical: [360, 360], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked", "driver.wifi", "driver.websocket", "driver.tone", "driver.button"],
    tickHz: 60,
  },
});
