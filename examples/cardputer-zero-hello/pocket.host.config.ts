import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackCardputerZeroHdmi } from "../../targets/m5stack-cardputer-zero/index.ts";

export default defineHostConfig({
  host: m5stackCardputerZeroHdmi,
  app: {
    id: "dev.pocketjs.cardputer-zero.hello",
    title: "Cardputer Zero Hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "cardputer-zero-hello",
    framework: "solid",
    viewport: { fixed: { logical: [360, 640], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 60,
  },
});
