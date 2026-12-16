import { defineNativeModule } from "../../core/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";

/** Pure ESP-IDF board support component (`m5_bsp_sticks3`, no PocketJS dependency). */
export const m5stackStickS3Bsp = defineNativeModule({
  id: "m5-bsp-sticks3",
  root: import.meta.dir,
  description: "M5Stack StickS3 (K150) BSP (ST7789V2 display, PM1 PMIC, keys, BMI270 IMU, mic, speaker)",
  espIdf: {
    components: ["bsp/m5_bsp_sticks3"],
    requires: ["m5_bsp_sticks3", "heap", "log"],
  },
});

/**
 * Optional composable StickS3 peripheral bridge (keys + ISR timestamps, PM1
 * battery & power key, IMU, microphone level, speaker tones, brightness, NVS).
 */
export const m5stackStickS3Peripherals = defineNativeModule({
  id: "m5-sticks3-peripherals",
  root: import.meta.dir,
  depends: [m5stackStickS3Bsp],
  espIdf: {
    components: ["modules/m5_sticks3_peripherals"],
    requires: ["m5_sticks3_peripherals"],
  },
  hooks: {
    headers: ["m5_sticks3_peripherals.h"],
    init: "m5_sticks3_peripherals_init",
    beforeFrame: "m5_sticks3_peripherals_before_frame",
    afterFrame: "m5_sticks3_peripherals_after_frame",
    onRequest: "m5_sticks3_peripherals_on_request",
  },
  bridge: {
    fields: [
      "bridged",
      "uptimeMs",
      "presentedMs",
      "keyFront",
      "keySide",
      "frontPressMs",
      "sidePressMs",
      "batteryLevel",
      "charging",
      "imuOk",
      "accelX",
      "accelY",
      "accelZ",
      "gyroX",
      "gyroY",
      "gyroZ",
      "micOn",
      "micDb",
      "micPeakDb",
      "seed",
      "best",
    ],
    events: [{ event: "powerKey", field: "powerClicks", op: "increment" }],
  },
});

/**
 * Composable M5Stack StickS3 (K150) target (ESP32-S3, 135x240 IPS, 8 MB PSRAM).
 * Supports JS (default) and MicroTS AOT.
 */
export const m5stackStickS3 = createEspIdfBoardTarget({
  id: "m5-sticks3",
  title: "M5Stack StickS3 (ESP32-S3, 135x240 IPS)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackStickS3Bsp],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "none",
});

export default m5stackStickS3;
