import { defineHostConfig } from "@pocketjs/framework/host-config";
import { sugaratRound } from "../../targets/sugarat-esp32s3-round/index.ts";

export default defineHostConfig({
  host: sugaratRound,
  app: {
    id: "dev.pocketjs.sugarat.drivers",
    title: "Sugarat Drivers",
    version: "0.1.0",
    entry: "main.tsx",
    output: "sugarat-drivers",
    framework: "solid",
    viewport: { fixed: { logical: [360, 360], presentation: "native" } },
    // driver.* ids make `pocket check` reject a target without these providers.
    features: ["input.touch", "text.glyphs.baked", "driver.battery", "driver.backlight", "driver.tone"],
    tickHz: 60,
  },
});
