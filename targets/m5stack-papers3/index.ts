import { defineNativeModule, provideDriver } from "../../core/index.ts";
import { std } from "../../drivers/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";
import { epaper } from "./drivers.ts";

export { epaper } from "./drivers.ts";

/** Pure ESP-IDF board support component (`m5_bsp_papers3`, no PocketJS dependency). */
export const m5stackPaperS3Bsp = defineNativeModule({
  id: "m5-bsp-papers3",
  root: import.meta.dir,
  description:
    "M5Stack PaperS3 BSP: 4.7\" 540x960 streaming parallel ED047TC1 E-Ink (pure C), direct I2C GT911 touch, microSD, BMI270 IMU, BM8563 RTC, battery ADC, buzzer",
  espIdf: {
    components: ["bsp/m5_bsp_papers3"],
    requires: ["m5_bsp_papers3"],
  },
});

/** PaperS3 custom E-Ink display output (`m5_target/papers3.h`, `m5_target/epd_display.h`). */
export const m5stackPaperS3Host = defineNativeModule({
  id: "m5-target-papers3",
  root: import.meta.dir,
  depends: [m5stackPaperS3Bsp],
  espIdf: {
    components: ["host/m5_target_papers3"],
    requires: ["m5_target_papers3", "nvs_flash", "freertos", "heap", "log"],
  },
  bridge: {
    fields: ["pointerX", "pointerY", "pointerDown"],
  },
});

/**
 * Native providers of the standard driver interfaces `battery`, `imu`, and
 * `tone`, plus `m5stack.papers3.epaper`. Part of the base target.
 */
export const m5stackPaperS3Drivers = defineNativeModule({
  id: "m5-papers3-drivers",
  root: import.meta.dir,
  depends: [m5stackPaperS3Host],
  drivers: [
    provideDriver(std.battery),
    provideDriver(std.imu),
    provideDriver(std.tone),
    provideDriver(epaper),
  ],
  espIdf: {
    components: ["modules/m5_papers3_drivers"],
    requires: ["m5_papers3_drivers"],
  },
  hooks: {
    headers: ["m5_papers3_drivers.h"],
    init: "m5_papers3_drivers_init",
  },
});

/**
 * Composable M5Stack PaperS3 target (ESP32-S3R8, 8 MB Octal PSRAM, 16 MB QIO
 * Flash, 4.7" 540x960 portrait E-Ink, GT911 capacitive touch).
 * Supports both JS (QuickJS, default) and AOT (MicroTS -> Rust) modes.
 */
export const m5stackPaperS3 = createEspIdfBoardTarget({
  id: "m5stack-papers3",
  title: "M5Stack PaperS3 (ESP32-S3R8, 540x960 E-Ink, GT911 Touch)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackPaperS3Drivers],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "in-place",
  defaultAotTextureBudget: 1024 * 1024,
});

export default m5stackPaperS3;
