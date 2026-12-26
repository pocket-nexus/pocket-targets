import { defineHostConfig } from "@pocketjs/framework/host-config";
import { garminNuvi250 } from "../../targets/garmin-nuvi250/index.ts";

export default defineHostConfig({
  host: garminNuvi250,
  app: {
    id: "dev.pocketjs.garmin-nuvi250.dashboard",
    title: "nuvi dashboard",
    version: "0.1.0",
    entry: "main.tsx",
    output: "nuvi250-dashboard",
    framework: "solid",
    viewport: { fixed: { logical: [320, 240], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 30,
    aot: true,
    model: "compiled",
  },
});
