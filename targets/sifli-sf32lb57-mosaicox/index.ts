// SiFli SF32LB57 MosaicoX (N16R8 QSPI) composable board target.
//
// Display: 480x480 CO5300 AMOLED (QSPI + EPIC hardware scaling/blending, 180° rotated)
// Touch:   CST9220 capacitive touch over I2C
// Power:   TCA9555 I2C2 rail expander (`mosaico_power_on`)
// Button:  KEY1 mapped to `POCKET_BTN_CROSS`
// SDK:     SiFli / RT-Thread SDK (SCons)
import { defineNativeModule } from "../../core/index.ts";
import { createSifliBoardTarget } from "../../kits/sifli/index.ts";
import { SIFLI_SF32LB57_MOSAICOX_BOARD } from "./board.ts";

export {
  SIFLI_SF32LB57_MOSAICOX_BOARD,
  SIFLI_SF32LB57_MOSAICOX_BOARD_SEARCH_PATH,
  SIFLI_SF32LB57_MOSAICOX_BSP_DIR,
  SIFLI_SF32LB57_MOSAICOX_PERIPHERALS_DIR,
  SIFLI_SF32LB57_MOSAICOX_PTAB,
  SIFLI_SF32LB57_MOSAICOX_ROOT,
} from "./board.ts";

/** MosaicoX board power rail + panel rotation helper (`mosaico.c`). */
export const sifliSf32lb57MosaicoXBoard = defineNativeModule({
  id: "sifli-sf32lb57-mosaicox-board",
  root: import.meta.dir,
  description: "SiFli SF32LB57 MosaicoX TCA9555 power rails and 180-degree panel rotation",
  sifli: {
    sources: ["bsp/mosaico.c"],
    includeDirs: ["bsp"],
  },
});

const KCONFIG_PROJ = `config CUSTOM_MEM_MAP
    bool
    select custom_mem_map
    default y if !SOC_SIMULATOR

# The touch reader sleeps 1000 / this many ms after each report.
config BSP_TOUCH_SAMPLE_HZ
    int
    default 500

# The board has the 55 KB of SRAM that PocketJS's draw list code takes. The
# default stands here and not in proj.conf, because the SDK rejects a proj.conf
# with an unknown option and PocketJS 0.18.0 does not have this one.
config POCKETJS_SRAM_CODE
    bool
    default y`;

/** Composable SiFli SF32LB57 MosaicoX board target (SiFli SDK / SCons). */
export const sifliSf32lb57MosaicoX = createSifliBoardTarget({
  id: "sifli-sf32lb57-mosaicox",
  title: "SiFli SF32LB57 MosaicoX",
  board: SIFLI_SF32LB57_MOSAICOX_BOARD,
  chip: "SF32LB57",
  memory: "nor",
  root: import.meta.dir,
  host: "pocket.host.json",
  boardSearchPath: "boards",
  hostMain: "host/main.c",
  projConf: ["proj.conf"],
  kconfigProj: KCONFIG_PROJ,
  baseModules: [sifliSf32lb57MosaicoXBoard],
  defaultBaud: 1000000,
});

export default sifliSf32lb57MosaicoX;
