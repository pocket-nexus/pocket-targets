import { defineNativeModule } from "../../../core/index.ts";
import { m5stackStopwatchHost } from "../../../targets/m5stack-stopwatch/index.ts";

/** Keys A and B of the StopWatch as LEFT and RIGHT. */
export const orbsKeys = defineNativeModule({
  id: "orbs-keys",
  root: import.meta.dir,
  depends: [m5stackStopwatchHost],
  espIdf: { components: ["orbs_keys"], requires: ["orbs_keys"] },
  hooks: { headers: ["orbs_keys.h"], buttons: "orbs_keys_buttons" },
});
