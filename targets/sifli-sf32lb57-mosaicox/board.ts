// Pure path/metadata exports for the SiFli SF32LB57 MosaicoX board package.
// Intentionally free of `@pocketjs/framework` imports so non-PocketJS firmware
// tools (e.g. standalone SCons builds) can resolve board/BSP/peripheral paths
// without installing PocketJS.
import { resolve } from "node:path";

export const SIFLI_SF32LB57_MOSAICOX_BOARD = "sf32lb57ey_mosaicox_n16r8-qspi" as const;
export const SIFLI_SF32LB57_MOSAICOX_ROOT = resolve(import.meta.dir);
export const SIFLI_SF32LB57_MOSAICOX_BOARD_SEARCH_PATH = resolve(import.meta.dir, "boards");
export const SIFLI_SF32LB57_MOSAICOX_PERIPHERALS_DIR = resolve(import.meta.dir, "peripherals");
export const SIFLI_SF32LB57_MOSAICOX_BSP_DIR = resolve(import.meta.dir, "bsp");
export const SIFLI_SF32LB57_MOSAICOX_PTAB = resolve(
  import.meta.dir,
  "boards",
  SIFLI_SF32LB57_MOSAICOX_BOARD,
  "ptab.json",
);
