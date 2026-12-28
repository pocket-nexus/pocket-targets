import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackStopwatch } from "../../targets/m5stack-stopwatch/index.ts";

export default defineHostConfig({
  host: m5stackStopwatch,
  app: {
    id: "dev.pocketjs.stopwatch.orb",
    title: "Thinking Orb",
    version: "0.1.0",
    entry: "main.tsx",
    output: "stopwatch-orb",
    framework: "solid",
    viewport: { fixed: { logical: [466, 466], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 60,
  },
});
