import { defineHostConfig } from "@pocketjs/framework/host-config";
import { trimuiBrick } from "../../targets/trimui-brick/index.ts";

export default defineHostConfig({
  host: trimuiBrick,
  app: {
    id: "dev.pocketjs.trimui-brick.hello",
    title: "PocketJS on the Brick",
    version: "0.1.0",
    entry: "main.tsx",
    output: "trimui-brick-hello",
    framework: "solid",
    viewport: { fixed: { logical: [512, 384], presentation: "native" } },
    features: ["input.buttons", "text.glyphs.baked", "audio.pcm"],
    tickHz: 60,
  },
});
