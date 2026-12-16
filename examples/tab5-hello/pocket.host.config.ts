import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackTab5 } from "../../targets/m5stack-tab5/index.ts";

export default defineHostConfig({
  host: m5stackTab5,
  app: {
    id: "dev.pocket.targets.tab5.hello",
    title: "Tab5 Hello",
    version: "0.1.0",
    author: "Pocket Nexus",
    entry: "main.tsx",
    output: "tab5-hello",
    framework: "solid",
    viewport: { logical: [640, 360], presentation: "native" },
    features: ["input.touch", "text.glyphs.baked"],
  },
});
