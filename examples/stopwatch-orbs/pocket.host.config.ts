import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackStopwatch } from "../../targets/m5stack-stopwatch/index.ts";
import { orbsKeys } from "./keys/index.ts";

export default defineHostConfig({
  host: m5stackStopwatch.compose({ mode: "js", modules: [orbsKeys] }),
  app: {
    id: "dev.pocketjs.stopwatch.orbs",
    title: "Thinking Orbs",
    version: "0.1.0",
    entry: "main.tsx",
    output: "stopwatch-orbs",
    framework: "solid",
    viewport: { fixed: { logical: [466, 466], presentation: "native" } },
    features: ["input.touch", "input.buttons", "text.glyphs.baked"],
    tickHz: 60,
  },
});
