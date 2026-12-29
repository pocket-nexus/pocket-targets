import { defineNativeModule } from "../../core/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";
import { espIdfBus } from "../../kits/esp-idf/bus.ts";

/** Pure ESP-IDF board support component (`m5_bsp_tab5`, no PocketJS dependency). */
export const m5stackTab5Bsp = defineNativeModule({
  id: "m5-bsp-tab5",
  root: import.meta.dir,
  description: "M5Stack Tab5 BSP (power, MIPI-DSI ST7121/ILI9881C, touch ST7123/GT911, IMU, RTC, audio, RS485, SD)",
  espIdf: {
    components: ["bsp/m5_bsp_tab5"],
    requires: ["m5_bsp_tab5"],
  },
});

/** Board host handle accessor (`m5_target/tab5.h`) for composed peripheral modules. */
export const m5stackTab5Host = defineNativeModule({
  id: "m5-target-tab5",
  root: import.meta.dir,
  depends: [m5stackTab5Bsp],
  espIdf: {
    components: ["host/m5_target_tab5"],
    requires: ["m5_target_tab5", "esp_driver_dma", "esp_lcd", "esp_mm", "freertos", "heap", "log"],
  },
  bridge: {
    fields: ["pointerX", "pointerY", "pointerDown"],
  },
});

/**
 * Optional composable Tab5 standard peripheral bridge (INA226 power monitor,
 * switches, RX8130CE RTC, BMI270 IMU, CPU temperature, USB/headphone detect,
 * I2C scan, GPIO test, RS485, SD card listing, backlight, sleep/power-off).
 */
export const m5stackTab5Peripherals = defineNativeModule({
  id: "m5-tab5-peripherals",
  root: import.meta.dir,
  depends: [m5stackTab5Host],
  espIdf: {
    components: ["modules/m5_tab5_peripherals"],
    requires: ["m5_tab5_peripherals"],
  },
  hooks: {
    headers: ["m5_tab5_peripherals.h"],
    init: "m5_tab5_peripherals_init",
    beforeFrame: "m5_tab5_peripherals_before_frame",
    onRequest: "m5_tab5_peripherals_on_request",
  },
  bridge: {
    fields: [
      "hostAttached",
      "rtcYear",
      "rtcMonth",
      "rtcDay",
      "rtcHour",
      "rtcMinute",
      "rtcSecond",
      "busVoltage",
      "shuntCurrent",
      "cpuTemperature",
      "accelX",
      "accelY",
      "accelZ",
      "gyroX",
      "gyroY",
      "gyroZ",
      "usbCConnected",
      "usbAConnected",
      "headphoneConnected",
      "cameraCapturing",
      "panelIc",
      "sdList",
      "rs485Text",
      "sdDirectories",
      "i2cAddresses",
    ],
    events: [
      { event: "sdScan", field: "sdScans", op: "increment" },
      { event: "i2cScan", field: "i2cScans", op: "increment" },
      { event: "rs485", field: "rs485Chunks", op: "add" },
    ],
  },
});

/**
 * `globalThis.pocketBus` for drivers in TypeScript, on PORT.A: yellow G53,
 * white G54 (https://docs.m5stack.com/en/core/Tab5, "HY2.0-4P"). The board's
 * bring-up has switched its 5 V on.
 */
export const m5stackTab5Bus = espIdfBus({ ports: { A: [53, 54] } });

/**
 * Composable M5Stack Tab5 target (ESP32-P4, 720x1280 MIPI-DSI turned landscape
 * 640x360 @2x, dual-lane PPA, touch). Supports JS (default) and MicroTS AOT.
 */
export const m5stackTab5 = createEspIdfBoardTarget({
  id: "m5stack-tab5",
  title: "M5Stack Tab5 (ESP32-P4, 1280x720 MIPI-DSI, Touch)",
  chip: "esp32p4",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackTab5Host],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "preload",
});

export default m5stackTab5;
