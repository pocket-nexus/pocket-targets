import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";
import { espIdfBus } from "../../kits/esp-idf/bus.ts";
import { m5stackAtomS3Bsp } from "../m5stack-atoms3/index.ts";

/**
 * `globalThis.pocketBus` for drivers in TypeScript. The board's only port,
 * PORT.CUSTOM, is "A" here: yellow G2, white G1
 * (https://docs.m5stack.com/en/core/AtomS3R, "HY2.0-4P"). Its 5 V is always on.
 */
export const m5stackAtomS3RBus = espIdfBus({ ports: { A: [2, 1] } });

/**
 * Composable M5Stack AtomS3R target (ESP32-S3-PICO-1-N8R8, 128x128 IPS, 8 MB
 * PSRAM). Supports JS (default) and MicroTS AOT. `m5stackAtomS3` is the image
 * without PSRAM for the AtomS3 and the AtomS3R.
 */
export const m5stackAtomS3R = createEspIdfBoardTarget({
  id: "m5stack-atoms3r",
  title: "M5Stack AtomS3R (ESP32-S3, 128x128 IPS)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackAtomS3Bsp],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "none",
});

export default m5stackAtomS3R;
