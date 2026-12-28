import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackPaperMono } from "../../targets/m5stack-papermono/index.ts";

export default defineHostConfig({
  host: m5stackPaperMono,
  app: {
    id: "dev.pocketjs.papermono.hello",
    title: "PaperMono Hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "papermono-hello",
    framework: "solid",
    viewport: { fixed: { logical: [480, 800], presentation: "native" } },
    features: ["input.touch", "input.buttons", "text.glyphs.baked", "driver.backlight", "driver.m5stack.epaper"],
    tickHz: 60,
  },
});
