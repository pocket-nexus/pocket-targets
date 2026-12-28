import { defineHostConfig } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "../../core/index.ts";
import { m5stackStopwatch } from "../../targets/m5stack-stopwatch/index.ts";

/** Writes the application's `bench …` requests to the serial log. */
const orbBenchLog = defineNativeModule({
  id: "orb-bench-log",
  root: import.meta.dir,
  espIdf: {
    components: ["bench/orb_bench_log"],
    requires: ["orb_bench_log"],
    sdkconfig: ["CONFIG_POCKET_APP_PROFILE=y"],
  },
  hooks: { headers: ["orb_bench_log.h"], onRequest: "orb_bench_log_request" },
});

export default defineHostConfig({
  host: m5stackStopwatch.compose({ mode: "js", modules: [orbBenchLog] }),
  app: {
    id: "dev.pocketjs.stopwatch.orb-bench",
    title: "Orb Bench",
    version: "0.1.0",
    entry: "bench.tsx",
    output: "stopwatch-orb-bench",
    framework: "solid",
    viewport: { fixed: { logical: [466, 466], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 60,
  },
});
