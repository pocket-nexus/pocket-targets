import { defineNativeModule, provideDriver } from "../../core/index.ts";
import { std } from "../../drivers/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";

/** Pure ESP-IDF board support component (`sugarat_round_bsp`, no PocketJS dependency). */
export const sugaratRoundBsp = defineNativeModule({
  id: "sugarat-round-bsp",
  root: import.meta.dir,
  description:
    "Sugarat ESP32-S3 Round Badge (sugarat-esp32s3-round) BSP: ST77916 360x360 QSPI LCD, CST816 touch, QMI8658, I2S speaker, power latch",
  espIdf: {
    components: ["bsp/sugarat_round_bsp"],
    requires: ["sugarat_round_bsp", "nvs_flash", "freertos", "heap", "log"],
  },
});

/**
 * Native providers of the standard driver interfaces on the Sugarat round badge:
 * `battery`, `backlight`, `tone`, `power`, `imu` and the one key as
 * `button` instance `key`. Part of the base target.
 */
export const sugaratRoundDrivers = defineNativeModule({
  id: "sugarat-round-drivers",
  root: import.meta.dir,
  depends: [sugaratRoundBsp],
  drivers: [
    provideDriver(std.battery),
    provideDriver(std.backlight),
    provideDriver(std.tone),
    provideDriver(std.power),
    provideDriver(std.imu),
    provideDriver(std.button, { name: "key" }),
  ],
  espIdf: {
    components: ["modules/sugarat_round_drivers"],
    requires: ["sugarat_round_drivers"],
  },
  hooks: {
    headers: ["sugarat_round_drivers.h"],
    init: "sugarat_round_drivers_init",
  },
});

/**
 * Composable Sugarat ESP32-S3 Round Badge target, upstream product id
 * `sugarat-esp32s3-round` (ESP32-S3R8, 1.85" 360x360 round ST77916 LCD
 * with TE-synced PSRAM double buffering, CST816 touch). Supports JS and AOT.
 */
export const sugaratRound = createEspIdfBoardTarget({
  id: "sugarat-esp32s3-round",
  title: "Sugarat Round Badge (ESP32-S3, 360x360 round LCD, Touch)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [sugaratRoundDrivers],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "in-place",
  defaultAotTextureBudget: 1024 * 1024,
});

export default sugaratRound;
