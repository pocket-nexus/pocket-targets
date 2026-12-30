import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackPaperS3 } from "../../targets/m5stack-papers3/index.ts";

export default defineHostConfig({
  host: m5stackPaperS3,
  app: {
    id: "dev.pocketjs.papers3.hello",
    title: "PaperS3 Hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "papers3-hello",
    framework: "solid",
    viewport: { fixed: { logical: [540, 960], presentation: "native" } },
    features: [
      "input.touch",
      "text.glyphs.baked",
      "driver.battery",
      "driver.imu",
      "driver.tone",
      "driver.m5stack.papers3.epaper",
    ],
    tickHz: 60,
  },
});
