// ArtInChip D125CxR-DEMO-V1.0 (demo132-nor) composable board target.
//
// SoC:     ArtInChip D125EDS (XuanTie E907F RV32IMAFC, 480 MHz, 32 MB PSRAM, 16 MB NOR)
// Display: 7" 1024x600 MIPI-DSI panel-ek79007ad (512x300 @2x, RGB565 double-buffered, GE2D CMDQ)
// Touch:   GT911 5-point capacitive touch on i2c0 (RST=PA.10, INT=PA.11)
// SDK:     ArtInChip Luban-Lite 1.3.3 (RT-Thread / SCons)
import { defineNativeModule } from "../../core/index.ts";
import { createAicBoardTarget } from "../../kits/aic/index.ts";

/** Standalone ArtInChip D125CxR-DEMO-V1.0 BSP module (`aic_d125_bsp.c`). */
export const aicD125Demo132Bsp = defineNativeModule({
  id: "aic-d125-demo132-bsp",
  root: import.meta.dir,
  description: "ArtInChip D125CxR-DEMO-V1.0 (demo132-nor) board support unit",
  aic: {
    sources: ["bsp/aic_d125_bsp.c"],
    includeDirs: ["bsp"],
  },
});

/** Composable ArtInChip D125CxR-DEMO-V1.0 board target (Luban-Lite / SCons). */
export const aicD125Demo132 = createAicBoardTarget({
  id: "aic-d125-demo132",
  title: "ArtInChip D125CxR-DEMO-V1.0",
  chip: "d12p",
  board: "demo132-nor",
  kernel: "rt-thread",
  app: "pocketjs",
  imageName: "d12p_demo132-nor_v1.0.0.img",
  root: import.meta.dir,
  host: "pocket.host.json",
  hostMain: "host/main.c",
  defconfig: ["defconfig"],
  baseModules: [aicD125Demo132Bsp],
  defaultBaud: 115200,
});

export default aicD125Demo132;
