import { defineHostConfig } from "@pocketjs/framework/host-config";
import { nintendoDsi } from "../../targets/nintendo-dsi/index.ts";

export default defineHostConfig({
  host: nintendoDsi,
  app: {
    id: "dev.pocketjs.nintendo-dsi.hello",
    title: "PocketJS on the DSi",
    version: "0.1.0",
    entry: "main.tsx",
    output: "nintendo-dsi-hello",
    framework: "solid",
    viewport: { fixed: { logical: [256, 192], presentation: "native" } },
    features: ["input.buttons", "text.glyphs.baked"],
    tickHz: 60,
  },
});
