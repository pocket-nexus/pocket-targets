import { defineNativeModule } from "../../core/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";

/** Pure ESP-IDF board support component (`m5_bsp_corep4x`, no PocketJS dependency). */
export const m5stackCoreP4XBsp = defineNativeModule({
  id: "m5-bsp-corep4x",
  root: import.meta.dir,
  description: "M5Stack CoreP4X (C157) BSP (ST7102 480x480 MIPI-DSI, CST3530 touch, PM1, IOE1, IMU, RTC, audio, Ethernet)",
  espIdf: {
    components: ["bsp/m5_bsp_corep4x"],
    requires: ["m5_bsp_corep4x"],
  },
});

/** Board host handle accessor (`m5_target/corep4x.h`) for composed peripheral modules. */
export const m5stackCoreP4XHost = defineNativeModule({
  id: "m5-target-corep4x",
  root: import.meta.dir,
  depends: [m5stackCoreP4XBsp],
  espIdf: {
    components: ["host/m5_target_corep4x"],
    requires: ["m5_target_corep4x", "esp_driver_dma", "esp_lcd", "esp_mm", "freertos", "heap", "log"],
  },
  bridge: {
    fields: ["pointerX", "pointerY", "pointerDown"],
  },
});

/**
 * Composable M5Stack CoreP4X (C157) target (ESP32-P4 rev 3, 480x480 MIPI-DSI
 * dual-framebuffer 180-degree rotated, dual-lane PPA, CST3530 touch).
 * Supports JS (default) and MicroTS AOT.
 */
export const m5stackCoreP4X = createEspIdfBoardTarget({
  id: "m5stack-corep4x",
  title: "M5Stack CoreP4X (ESP32-P4, 480x480 MIPI-DSI, Touch)",
  chip: "esp32p4",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackCoreP4XHost],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "preload",
});

export default m5stackCoreP4X;
