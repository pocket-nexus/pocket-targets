import { defineNativeModule } from "../../core/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";

/** Pure ESP-IDF board support component (`m5_bsp_stopwatch`, no PocketJS dependency). */
export const m5stackStopwatchBsp = defineNativeModule({
  id: "m5-bsp-stopwatch",
  root: import.meta.dir,
  description: "M5Stack StopWatch (C152) BSP (CO5300 AMOLED, CST820 touch, PM1, IOE1, BMI270, RX8130, audio, vibration)",
  espIdf: {
    components: ["bsp/m5_bsp_stopwatch"],
    requires: ["m5_bsp_stopwatch"],
  },
});

/** Board host handle accessor (`m5_target/stopwatch.h`) for composed peripheral modules. */
export const m5stackStopwatchHost = defineNativeModule({
  id: "m5-target-stopwatch",
  root: import.meta.dir,
  depends: [m5stackStopwatchBsp],
  espIdf: {
    components: ["host/m5_target_stopwatch"],
    requires: ["m5_target_stopwatch", "nvs_flash", "freertos", "heap", "log"],
  },
  bridge: {
    fields: ["pointerX", "pointerY", "pointerDown"],
  },
});

/**
 * Composable M5Stack StopWatch (C152) target (ESP32-S3, 466x466 round AMOLED
 * with TE-synced PSRAM double buffering, CST820 touch). Supports JS and AOT.
 */
export const m5stackStopwatch = createEspIdfBoardTarget({
  id: "m5stack-stopwatch",
  title: "M5Stack StopWatch (ESP32-S3, 466x466 AMOLED, Touch)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackStopwatchHost],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "in-place",
  defaultAotTextureBudget: 1024 * 1024,
});

export default m5stackStopwatch;
