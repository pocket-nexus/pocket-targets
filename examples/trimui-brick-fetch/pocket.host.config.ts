import { defineHostConfig } from "@pocketjs/framework/host-config";
import { trimuiBrick } from "../../targets/trimui-brick/index.ts";

export default defineHostConfig({
  // The worker reaches this host over HTTPS and no other.
  host: trimuiBrick.compose({ allowHosts: ["hacker-news.firebaseio.com"] }),
  app: {
    id: "dev.pocketjs.trimui-brick.fetch",
    title: "Fetch on the Brick",
    version: "0.1.0",
    entry: "main.tsx",
    output: "trimui-brick-fetch",
    framework: "solid",
    viewport: { fixed: { logical: [512, 384], presentation: "native" } },
    features: ["input.buttons", "text.glyphs.baked"],
    tickHz: 60,
    worker: {
      entry: "worker.ts",
      nodes: [{ name: "http", kind: "http" }],
      channels: [
        { name: "reload", kind: "ring", direction: "ui-to-worker", recordBytes: 1, capacity: 1 },
        { name: "story", kind: "snapshot", direction: "worker-to-ui", recordBytes: 1024, capacity: 1 },
      ],
    },
  },
});
