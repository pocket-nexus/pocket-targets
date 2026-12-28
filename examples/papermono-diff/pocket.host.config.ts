import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackPaperMono } from "../../targets/m5stack-papermono/index.ts";

export default defineHostConfig({
  host: m5stackPaperMono.compose({
    sdkconfig: ["CONFIG_M5_PAPERMONO_EPD_1BPP=y", "CONFIG_M5_PAPERMONO_EPD_LOG=y"],
  }),
  app: {
    id: "dev.pocketjs.papermono.diff",
    title: "PaperMono 1bpp",
    version: "0.1.0",
    entry: "main.tsx",
    output: "papermono-diff",
    framework: "solid",
    viewport: { fixed: { logical: [480, 800], presentation: "native" } },
    features: ["input.touch", "input.buttons", "text.glyphs.baked", "driver.m5stack.epaper"],
    tickHz: 60,
  },
});
