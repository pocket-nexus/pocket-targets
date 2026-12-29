import { defineNativeModule } from "../../core/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";
import { espIdfBus } from "../../kits/esp-idf/bus.ts";

/** Pure ESP-IDF board support component (`m5_bsp_cores3`, no PocketJS dependency). */
export const m5stackCoreS3Bsp = defineNativeModule({
  id: "m5-bsp-cores3",
  root: import.meta.dir,
  description: "M5Stack CoreS3 / CoreS3 SE / CoreS3 Lite BSP (ILI9342 display, FT6336 touch, AXP2101 and AW9523B power)",
  espIdf: {
    components: ["bsp/m5_bsp_cores3"],
    requires: ["m5_bsp_cores3", "freertos", "heap", "log"],
  },
});

/** Switches on the 5 V of the ports and the M5-Bus, which is off after the bring-up. */
const portPower = defineNativeModule({
  id: "m5-cores3-port-power",
  root: import.meta.dir,
  depends: [m5stackCoreS3Bsp],
  hooks: { headers: ["m5_cores3/board.h"], init: "m5_cores3_ports_power_init" },
});

/**
 * `globalThis.pocketBus` for drivers in TypeScript, on the three ports of the
 * CoreS3. PORT.A: yellow G2, white G1; PORT.B: yellow G9, white G8; PORT.C:
 * yellow G17, white G18 (https://docs.m5stack.com/en/core/CoreS3, "HY2.0-4P").
 */
export const m5stackCoreS3Bus = espIdfBus({ ports: { A: [2, 1], B: [9, 8], C: [17, 18] }, depends: [portPower] });
/**
 * The same for the CoreS3 SE and the CoreS3 Lite, which have PORT.A only
 * (https://docs.m5stack.com/en/core/M5CoreS3%20SE and
 * https://docs.m5stack.com/en/core/CoreS3-Lite, "HY2.0-4P").
 */
export const m5stackCoreS3SEBus = espIdfBus({ ports: { A: [2, 1] }, depends: [portPower] });

/**
 * Composable M5Stack CoreS3 target (ESP32-S3, 320x240 IPS, touch, 8 MB PSRAM).
 * One image runs on the CoreS3, the CoreS3 SE and the CoreS3 Lite. Supports JS
 * (default) and MicroTS AOT.
 */
export const m5stackCoreS3 = createEspIdfBoardTarget({
  id: "m5stack-cores3",
  title: "M5Stack CoreS3 / CoreS3 SE / CoreS3 Lite (ESP32-S3, 320x240 IPS, Touch)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackCoreS3Bsp],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "none",
});

export default m5stackCoreS3;
