// Amazon Kindle Paperwhite 5 (11th Gen, MT8110 Bellatrix/Malbec) composable board target.
//
// SoC:     MediaTek MT8110 (dual-core ARM Cortex-A53, 32-bit armv7l, 474 MiB RAM)
// Display: 6.8" 1236x1648 300 PPI Carta 1200 E-Ink (`hwtcon_v2`, 618x824 @2x, Y8)
// Touch:   Parade TrueTouch `pt_mt` Type-B multi-touch (5 contacts, pressure/major)
// Light:   Dual-tone cold + warm frontlight (`fp9966-bl0/1` via `com.lab126.powerd`)
import { defineNativeModule } from "../../core/index.ts";
import { createKindleBoardTarget } from "../../kits/kindle/adapter.ts";

/** Standalone Kindle Paperwhite 5 Linux BSP (`kindle_kpw5_bsp.c`, no PocketJS dependency). */
export const kindleKpw5Bsp = defineNativeModule({
  id: "kindle-kpw5-bsp",
  root: import.meta.dir,
  description: "Amazon Kindle Paperwhite 5 (MT8110 Bellatrix) Linux BSP (hwtcon_v2, pt_mt, fp9966, bd71827)",
  kindle: {
    sources: ["bsp/kindle_kpw5_bsp.c"],
    includeDirs: ["bsp"],
  },
});

/** Board host handle accessor (`kindle_kpw5_host.h`) for composed peripheral modules. */
export const kindleKpw5Host = defineNativeModule({
  id: "kindle-kpw5-host",
  root: import.meta.dir,
  depends: [kindleKpw5Bsp],
  kindle: {
    includeDirs: ["host"],
  },
  bridge: {
    fields: ["pointerX", "pointerY", "pointerDown"],
  },
});

/**
 * Optional composable Kindle KPW5 peripheral & E-Ink telemetry bridge
 * (battery, EPDC panel temperature & VCOM, waveform & refresh stats,
 * dual-tone cold/warm frontlight, touch pressure/major, wall clock).
 */
export const kindleKpw5Peripherals = defineNativeModule({
  id: "kindle-kpw5-peripherals",
  root: import.meta.dir,
  depends: [kindleKpw5Host],
  kindle: {
    sources: ["modules/kindle_kpw5_peripherals/kindle_kpw5_peripherals.c"],
    includeDirs: ["modules/kindle_kpw5_peripherals"],
  },
  hooks: {
    headers: ["kindle_kpw5_peripherals.h"],
    init: "kindle_kpw5_peripherals_init",
    beforeFrame: "kindle_kpw5_peripherals_before_frame",
    onRequest: "kindle_kpw5_peripherals_on_request",
  },
  bridge: {
    fields: [
      "hostAttached",
      "batteryLevel",
      "batteryCharging",
      "batteryVoltageMv",
      "batteryTempC",
      "batteryCycles",
      "panelTempC",
      "panelVcomMv",
      "panelWaveform",
      "refreshCount",
      "lastRefreshMs",
      "lastWaveform",
      "einkMode",
      "einkDither",
      "einkInverted",
      "frontlight",
      "warmth",
      "touchPressure",
      "touchMajor",
      "clockTime",
      "clockDate",
      "clockHour",
      "clockMinute",
      "clockSecond",
    ],
    events: [{ event: "powerKey", field: "powerClicks", op: "increment" }],
  },
});

/** Composable Amazon Kindle Paperwhite 5 board target (Kindle Linux / Zig CC + Cargo). */
export const kindleKpw5 = createKindleBoardTarget({
  id: "kindle-kpw5",
  title: "Amazon Kindle Paperwhite 5",
  rustTarget: "armv7-unknown-linux-gnueabihf",
  zigTarget: "arm-linux-musleabihf",
  zigCpu: "cortex_a53",
  root: import.meta.dir,
  host: "pocket.host.json",
  hostMain: "host/main.c",
  baseModules: [kindleKpw5Host],
  defaultHost: "kindle",
  defaultRemoteBaseDir: "/mnt/us/pocketjs",
});

export default kindleKpw5;
