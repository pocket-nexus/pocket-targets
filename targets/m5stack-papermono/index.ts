import { defineNativeModule, provideDriver } from "../../core/index.ts";
import { std } from "../../drivers/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";
import { epaper } from "./drivers.ts";

export { epaper } from "./drivers.ts";

/** Pure ESP-IDF board support component (`m5_bsp_papermono`, no PocketJS dependency). */
export const m5stackPaperMonoBsp = defineNativeModule({
  id: "m5-bsp-papermono",
  root: import.meta.dir,
  description:
    "M5Stack PaperMono (C153) BSP: 480x800 SSD1677 e-paper driven pixel by pixel, FT6336G touch, PM1, IOE1, front light, buzzer",
  espIdf: {
    components: ["bsp/m5_bsp_papermono"],
    requires: ["m5_bsp_papermono"],
  },
});

/** The panel as a PocketJS display (`m5_target/papermono.h`). */
export const m5stackPaperMonoHost = defineNativeModule({
  id: "m5-target-papermono",
  root: import.meta.dir,
  depends: [m5stackPaperMonoBsp],
  espIdf: {
    components: ["host/m5_target_papermono"],
    requires: ["m5_target_papermono", "nvs_flash", "freertos", "heap", "log"],
  },
  bridge: {
    fields: ["pointerX", "pointerY", "pointerDown"],
  },
});

/**
 * Native providers of the standard driver interfaces `battery`, `backlight`
 * (the front light), `tone` (the buzzer) and `power`, and of `m5stack.epaper`.
 * Part of the base target.
 */
export const m5stackPaperMonoDrivers = defineNativeModule({
  id: "m5-papermono-drivers",
  root: import.meta.dir,
  depends: [m5stackPaperMonoHost],
  drivers: [
    provideDriver(std.battery),
    provideDriver(std.backlight),
    provideDriver(std.tone),
    provideDriver(std.power),
    provideDriver(epaper),
  ],
  espIdf: {
    components: ["modules/m5_papermono_drivers"],
    requires: ["m5_papermono_drivers"],
  },
  hooks: {
    headers: ["m5_papermono_drivers.h"],
    init: "m5_papermono_drivers_init",
  },
});

/**
 * Composable M5Stack PaperMono (C153, C153-Lite) target (ESP32-S3R8, 3.97"
 * 480x800 e-paper, FT6336G touch). Supports JS and AOT. The display draws in
 * Gray8Class, which needs `POCKETJS_ROOT` with PocketJS 0.18.0.
 */
export const m5stackPaperMono = createEspIdfBoardTarget({
  id: "m5stack-papermono",
  title: "M5Stack PaperMono (ESP32-S3, 480x800 e-paper, Touch)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [m5stackPaperMonoDrivers],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "in-place",
  defaultAotTextureBudget: 1024 * 1024,
});

export default m5stackPaperMono;
